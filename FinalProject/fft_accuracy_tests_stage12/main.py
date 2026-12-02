"""Stage 12 live PSoC dashboard. FFT and LPF are calculated on the PSoC."""
import argparse
import binascii
import csv
import math
import secrets
import struct
import threading
import time
from collections import deque
from contextlib import ExitStack

MAGIC = b'\xa5\x5a\xf1\x12'
PACKET = struct.Struct('<4s28I65HH')  # 248 bytes, CRC-16/CCITT-FALSE
MODES = ('Preview (~10/s)', 'Every Nth FFT', 'All generated FFTs')
FIELD_NAMES = ('fs','cpu','seq','keep','cycle','count','acq','dsp','period','max_dsp',
               'inp','s2','s3','recon','gen','pub','blocks','skipped','overruns','profile',
               'mode','stride','cutoff','alpha','ack','result','mode_gen','mode_pub')


def lpf_coefficient(cutoff, fs):
    """Q15 coefficient for the digital one-pole -3 dB cutoff, integer Hz."""
    if not (0 < cutoff < fs / 2):
        raise ValueError(f'Cutoff must be above 0 and below {fs/2:g} Hz.')
    d = 2 * math.sin(math.pi * cutoff / fs)**2
    q = round(32768 * (math.sqrt(d*d + 2*d) - d))
    if not 1 <= q <= 27146:
        raise ValueError('Cutoff too low for Q15 precision. Choose a larger frequency.')
    return q


def actual_cutoff(q, fs):
    if not q:
        return 0.0
    a = q / 32768
    return fs / (2*math.pi) * math.acos(max(-1., 1-a*a/(2*(1-a))))


def make_command(cmd_id, mode, stride, cutoff, fs):
    if not 1 <= cmd_id <= 0xffffffff or mode not in (0, 1, 2):
        raise ValueError('Invalid command ID or mode.')
    if mode == 1:
        if not 2 <= stride <= 10000:
            raise ValueError('N must be an integer from 2 to 10000 (use All for N=1).')
    else:
        stride = 1
    q = lpf_coefficient(cutoff, fs) if cutoff else 0
    return f'!CFG,{cmd_id},{mode},{stride},{cutoff},{q}\n'.encode('ascii')


class FrameParser:
    """Incremental, CRC-checked parser. Every valid frame reaches on_frame."""
    def __init__(self, on_frame=None):
        self.partial = bytearray()
        self.text = bytearray()
        self.latest = None
        self.perf = None
        self.received = self.missing = self.invalid = self.resets = 0
        self.last_seq = None
        self.first_time = self.last_time = None
        self.recent = deque(maxlen=500)
        self.cpu_info = None
        self.fault = None
        self.on_frame = on_frame

    def diagnostic(self, data):
        self.text.extend(data)
        while b'\n' in self.text:
            line, _, rest = self.text.partition(b'\n')
            self.text = bytearray(rest)
            line = line.decode('ascii', errors='replace').strip()
            if line.startswith(('CPU_HZ=', 'FS=', 'DSP_RAM=', 'TWIDDLE_R=',
                                'REFERENCE_KERNEL=', 'FFT Analyzer:')):
                print(line, flush=True)
                if line.startswith('CPU_HZ='):
                    self.cpu_info = line
            elif line.startswith('ERROR'):
                if self.fault != line:
                    print(line, flush=True)
                self.fault = line
        if len(self.text) > 2048:
            self.text.clear()

    def feed(self, data):
        self.partial.extend(data)
        while True:
            idx = self.partial.find(MAGIC)
            if idx < 0:
                keep = next((i for i in range(3, 0, -1)
                             if self.partial.endswith(MAGIC[:i])), 0)
                end = len(self.partial) - keep
                self.diagnostic(self.partial[:end])
                del self.partial[:end]
                return
            if idx:
                self.diagnostic(self.partial[:idx])
                del self.partial[:idx]
            if len(self.partial) < PACKET.size:
                return
            packet = bytes(self.partial[:PACKET.size])
            if binascii.crc_hqx(packet[:-2], 0xffff) != int.from_bytes(packet[-2:], 'little'):
                self.invalid += 1
                del self.partial[0]
                continue
            del self.partial[:PACKET.size]
            self.text.clear()
            _, *values = PACKET.unpack(packet)
            f = dict(zip(FIELD_NAMES, values[:28]))
            bins = tuple(values[28:93])
            if not (0 < f['fs'] <= 1000000 and 0 < f['cpu'] <= 80000000 and
                    1 <= f['keep'] <= f['cycle'] <= 16 and f['profile'] in (0, 1) and
                    f['mode'] in (0, 1, 2) and 1 <= f['stride'] <= 10000 and
                    0 <= f['cutoff'] < f['fs']/2 and 0 <= f['alpha'] <= 27146 and
                    (f['cutoff'] == 0) == (f['alpha'] == 0) and f['result'] in (0, 1)):
                self.invalid += 1
                continue
            now = time.perf_counter()
            if self.last_seq is not None:
                delta = (f['seq'] - self.last_seq) & 0xffffffff
                if 0 < delta < 0x80000000:
                    self.missing += delta - 1
                else:
                    self.resets += 1
                    self.perf = None
                    self.recent.clear()
            if self.first_time is None:
                self.first_time = now
            self.last_time = now
            self.last_seq = f['seq']
            self.received += 1
            self.recent.append(now)
            self.latest = (f, bins)
            self.fault = None
            if f['count'] and f['period']:
                cpu, count = f['cpu'], f['count']
                us = lambda ticks, n=count: ticks * 1_000_000 / (cpu*n)
                self.perf = dict(rate=cpu*count/f['period'], acq=us(f['acq']),
                                 dsp=us(f['dsp']), maximum=us(f['max_dsp'], 1),
                                 period=us(f['period']))
                if f['profile']:
                    self.perf.update(inp=us(f['inp']), s2=us(f['s2']),
                                     s3=us(f['s3']), recon=us(f['recon']))
            else:
                self.perf = None  # new setting: do not display previous mode's benchmark
            if self.on_frame:
                self.on_frame(f, bins)

    def snapshot(self):
        now = time.perf_counter()
        times = [t for t in self.recent if now-t <= 3]
        rate = ((len(times)-1)/(times[-1]-times[0])
                if len(times)>1 and times[-1]>times[0] else 0.0)
        return (self.latest, self.perf, self.received, self.missing,
                self.invalid, self.resets, rate, self.last_time, self.fault)


def main():
    import serial
    import numpy as np
    import tkinter as tk
    from tkinter import ttk
    from matplotlib.figure import Figure
    from matplotlib.backends.backend_tkagg import FigureCanvasTkAgg, NavigationToolbar2Tk

    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--port', required=True, help='e.g. COM5')
    ap.add_argument('--baud', type=int, default=115200)
    ap.add_argument('--record', metavar='CSV', help='Save EVERY valid received spectrum to a new CSV file')
    args = ap.parse_args()
    if args.baud <= 0:
        ap.error('--baud must be positive and match the PSoC UART')
    stop = threading.Event()
    lock = threading.Lock()
    errors = []
    with ExitStack() as stack:
        ser = stack.enter_context(serial.Serial(args.port, args.baud, timeout=0.1,
                                                write_timeout=0.25))
        record = None
        if args.record:
            record = csv.writer(stack.enter_context(open(args.record, 'x', newline='', encoding='utf-8')))
            record.writerow(['host_unix_time', *FIELD_NAMES, *[f'bin_{i}' for i in range(65)]])

        def log_frame(f, bins):
            if record:
                record.writerow([f'{time.time():.6f}', *(f[k] for k in FIELD_NAMES), *bins])

        parser = FrameParser(log_frame if record else None)

        def reader():
            try:
                while not stop.is_set():
                    data = ser.read(min(4096, max(1, ser.in_waiting)))
                    if data:
                        with lock:
                            parser.feed(data)
            except (serial.SerialException, OSError) as exc:
                with lock:
                    errors.append(str(exc))
                stop.set()

        root = tk.Tk()
        root.title('PSoC 5LP | Stage 12 Spectrum Analyzer')
        root.geometry('1220x810')
        root.minsize(900, 650)
        root.columnconfigure(0, weight=1)
        root.rowconfigure(1, weight=1)
        header = ttk.Frame(root, padding=(12, 9))
        header.grid(row=0, column=0, sticky='ew')
        ttk.Label(header, text='PSoC 5LP  /  128-point spectrum analyzer',
                  font=('Segoe UI', 15, 'bold')).pack(side='left')
        ttk.Label(header, text=f'{args.port}  |  {args.baud:,} baud').pack(side='right')
        body = ttk.Panedwindow(root, orient='horizontal')
        body.grid(row=1, column=0, sticky='nsew', padx=10, pady=(0,10))
        plot_panel = ttk.Frame(body, padding=4)
        side = ttk.Frame(body, padding=8)
        body.add(plot_panel, weight=3)
        body.add(side, weight=2)
        fig = Figure(figsize=(7.6, 5.4), dpi=100, layout='tight')
        ax = fig.add_subplot(111)
        (line,) = ax.plot(np.zeros(65), np.zeros(65), lw=1.5, color='#157a84', marker='.', ms=3)
        marker = ax.axvline(0, color='#bd741b', linestyle='--', linewidth=1.1, visible=False,
                            label='LPF cutoff')
        ax.set(xlabel='Frequency (Hz)', ylabel='Peak amplitude (ADC counts)',
               title='Waiting for PSoC spectrum', xlim=(0,250000), ylim=(0,2048))
        ax.grid(True, alpha=.25)
        canvas = FigureCanvasTkAgg(fig, master=plot_panel)
        toolbar = NavigationToolbar2Tk(canvas, plot_panel, pack_toolbar=False)
        toolbar.update()
        toolbar.pack(side='bottom', fill='x')
        canvas.get_tk_widget().pack(side='top', fill='both', expand=True)
        canvas.draw()
        settings = ttk.LabelFrame(side, text='Device settings', padding=9)
        settings.pack(fill='x')
        lpf = tk.BooleanVar(value=False)
        cutoff = tk.StringVar(value='20000')
        mode = tk.IntVar(value=0)
        stride = tk.StringVar(value='100')
        message = tk.StringVar(value='Waiting for first valid Stage 12 frame...')
        current = tk.StringVar(value='Active: unknown')
        bandwidth = tk.StringVar(value='')
        autoscale = tk.BooleanVar(value=True)
        pending = None
        latest_fs = None
        last_plot = None
        old_fs = None
        initialized = False
        closing = False
        ttk.Checkbutton(settings, text='Enable low-pass filter', variable=lpf).grid(row=0,column=0,columnspan=2,sticky='w')
        ttk.Label(settings, text='Cutoff (Hz)').grid(row=1,column=0,sticky='w',pady=3)
        cutoff_entry = ttk.Entry(settings, textvariable=cutoff, width=15)
        cutoff_entry.grid(row=1,column=1,sticky='ew',pady=3)
        ttk.Separator(settings).grid(row=2,column=0,columnspan=2,sticky='ew',pady=6)
        for i, label in enumerate(MODES):
            ttk.Radiobutton(settings,text=label,variable=mode,value=i).grid(row=3+i,column=0,columnspan=2,sticky='w')
        ttk.Label(settings,text='N (decimation)').grid(row=6,column=0,sticky='w',pady=3)
        stride_entry = ttk.Entry(settings,textvariable=stride,width=15)
        stride_entry.grid(row=6,column=1,sticky='ew',pady=3)
        settings.columnconfigure(1,weight=1)
        ttk.Label(settings,textvariable=bandwidth,wraplength=330,justify='left').grid(row=7,column=0,columnspan=2,sticky='w',pady=5)

        def apply():
            nonlocal pending
            if latest_fs is None or pending is not None:
                return
            try:
                fc = int(cutoff.get()) if lpf.get() else 0
                if lpf.get() and fc <= 0:
                    raise ValueError('Enabled LPF requires a positive integer cutoff.')
                n = int(stride.get()) if mode.get()==1 else 1
                ident = secrets.randbelow(0xffffffff)+1
                cmd = make_command(ident,mode.get(),n,fc,latest_fs)
                ser.write(cmd)
                pending = (ident,time.monotonic(),mode.get(),n,fc)
                message.set('Sent. Waiting for PSoC acknowledgement...')
                apply_btn.configure(state='disabled')
            except (ValueError, serial.SerialException, OSError) as exc:
                message.set(str(exc))

        apply_btn = ttk.Button(settings,text='Apply to PSoC',command=apply,state='disabled')
        apply_btn.grid(row=8,column=0,columnspan=2,sticky='ew',pady=3)
        ttk.Label(settings,textvariable=message,wraplength=330,justify='left').grid(row=9,column=0,columnspan=2,sticky='w',pady=4)
        ttk.Label(settings,textvariable=current,wraplength=330,justify='left',font=('Segoe UI',10,'bold')).grid(row=10,column=0,columnspan=2,sticky='w',pady=3)
        ttk.Checkbutton(side,text='Auto-scale spectrum amplitude',variable=autoscale).pack(anchor='w',pady=5)
        stats = ttk.LabelFrame(side,text='Live performance',padding=8)
        stats.pack(fill='both',expand=True)
        stats_text = tk.StringVar(value='Waiting for data...')
        ttk.Label(stats,textvariable=stats_text,justify='left',font=('Consolas',10)).pack(anchor='nw')
        ttk.Label(side,text='CSV: '+(args.record or 'off (--record FILE to log every frame)'),wraplength=330).pack(anchor='w',pady=5)
        ttk.Label(side,text='All modes: ADC sampling rate unchanged. All mode skips raw blocks while TX is busy; it never discards a computed FFT.',wraplength=330,justify='left').pack(anchor='w')

        def refresh_controls(*_):
            cutoff_entry.configure(state='normal' if lpf.get() else 'disabled')
            stride_entry.configure(state='normal' if mode.get()==1 else 'disabled')
            capacity = args.baud/(10*PACKET.size)
            theoretical = (latest_fs/128 if latest_fs else 500000/128)
            try:
                n = max(1,int(stride.get()))
            except ValueError:
                n = 1
            target = 10 if mode.get()==0 else (theoretical/n if mode.get()==1 else theoretical)
            hint = (f'UART ceiling: {capacity:.1f} packets/s. Unpaced target: {target:.1f}/s. ' +
                    ('Generation will be paced.' if target>capacity and mode.get()!=0 else ''))
            bandwidth.set(hint)

        for v in (lpf,mode,stride):
            v.trace_add('write',refresh_controls)
        refresh_controls()

        def update():
            nonlocal latest_fs, last_plot, old_fs, initialized, pending
            if closing:
                return
            with lock:
                latest, perf, rx, missing, invalid, resets, rate, last_time, fault = parser.snapshot()
                error = errors[-1] if errors else fault
            if latest is None:
                stats_text.set(f'Waiting for Stage 12 packets\nValid: {rx}  Invalid: {invalid}\n'+(error or ''))
            else:
                f,bins = latest
                latest_fs=f['fs']
                if not initialized:
                    mode.set(f['mode']); lpf.set(bool(f['alpha']))
                    if f['cutoff']: cutoff.set(str(f['cutoff']))
                    if f['mode']==1: stride.set(str(f['stride']))
                    initialized=True
                    message.set('Ready. Change settings and press Apply.')
                    refresh_controls()
                if pending and f['ack']==pending[0]:
                    expected = (pending[2],pending[3],pending[4])
                    actual = (f['mode'],f['stride'],f['cutoff'])
                    expected_q = lpf_coefficient(pending[4],f['fs']) if pending[4] else 0
                    if f['result']:
                        message.set('PSoC rejected the configuration.')
                    elif actual==expected and f['alpha']==expected_q:
                        message.set('Applied and confirmed by PSoC.')
                    else:
                        message.set('Settings mismatch. Check RX and apply again.')
                    pending=None
                if pending and time.monotonic()-pending[1]>4:
                    message.set('No acknowledgement. Check UART RX wiring/settings and try again.')
                    pending=None
                apply_btn.configure(state='normal' if not pending and not error and not stop.is_set() else 'disabled')
                active_label = MODES[f['mode']]+(f" (N={f['stride']})" if f['mode']==1 else '')
                fc_actual=actual_cutoff(f['alpha'],f['fs'])
                current.set(f'Active: {active_label}\nLPF: '+(f"{f['cutoff']:,} Hz requested / {fc_actual:,.1f} Hz effective" if f['alpha'] else 'OFF'))
                if latest is not last_plot:
                    amps=np.asarray(bins)
                    freqs=np.arange(65)*f['fs']/128
                    line.set_data(freqs,amps)
                    if old_fs!=f['fs']:
                        ax.set_xlim(0,f['fs']/2); old_fs=f['fs']
                    if autoscale.get(): ax.set_ylim(0,max(100,float(amps.max())*1.15))
                    marker.set_xdata([fc_actual,fc_actual]); marker.set_visible(bool(f['alpha']))
                    ax.set_title('Filtered spectrum' if f['alpha'] else 'Unfiltered spectrum')
                    canvas.draw_idle()
                    last_plot=latest
                peak=max(range(1,65),key=lambda i:bins[i])
                stat=(f"ADC rate       {f['fs']:>12,} Hz\n"
                      f"Bin spacing    {f['fs']/128:>12.2f} Hz\n"
                      f"Peak frequency {peak*f['fs']/128:>12.1f} Hz\n"
                      f"Peak amplitude {bins[peak]:>12} counts\n\n")
                if perf:
                    stat+=(f"FFT generated  {perf['rate']:>12.2f} /s\n"
                           f"DSP mean       {perf['dsp']:>12.1f} us\n"
                           f"DSP max        {perf['maximum']:>12.1f} us\n"
                           f"Block interval {perf['acq']:>12.1f} us\n"
                           f"Score          {f['fs']*perf['rate']:>12,.0f}\n")
                else: stat+='Waiting for on-device benchmark\n'
                stat+=(f"PC received    {rate:>12.2f} /s\n\n"
                       f"Generated      {f['gen']:>12,}\n"
                       f"Queued for TX  {f['pub']:>12,}\n"
                       f"ADC blocks     {f['blocks']:>12,}\n"
                       f"Raw skips      {f['skipped']:>12,}\n"
                       f"Overruns       {f['overruns']:>12,}\n"
                       f"Mode FFTs      {f['mode_gen']:>12,}\n"
                       f"Mode TX        {f['mode_pub']:>12,}\n"
                       f"Mode unsent    {(f['mode_gen']-f['mode_pub'])&0xffffffff:>12,}\n\n"
                       f"Valid PC frames{rx:>12,}\n"
                       f"Missing packets{missing:>12,}\n"
                       f"CRC/format err {invalid:>12,}\n"
                       f"Resets/repeats {resets:>12,}")
                if error: stat+='\n\n'+error
                elif last_time and time.perf_counter()-last_time>4: stat+='\n\nNo recent frames'
                stats_text.set(stat)
            root.after(50,update)

        def close():
            nonlocal closing
            closing=True; stop.set(); root.destroy()

        root.protocol('WM_DELETE_WINDOW',close)
        thread=threading.Thread(target=reader,daemon=True)
        thread.start()
        print(f'Connected to {args.port}; frame size {PACKET.size} bytes.',flush=True)
        try:
            root.after(50,update)
            root.mainloop()
        finally:
            stop.set(); thread.join(timeout=1)


if __name__=='__main__':
    main()
