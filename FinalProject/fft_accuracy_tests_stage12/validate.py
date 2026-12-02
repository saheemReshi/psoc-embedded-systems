"""Validate Stage 12 spectra at 500 kSPS; optional LPF and streaming checks."""
import argparse
import csv
import math
import json
import secrets
import statistics
import time
from pathlib import Path
from main import FrameParser, FIELD_NAMES, make_command, lpf_coefficient, actual_cutoff

ROOT = Path(__file__).resolve().parent
CASES = json.loads((ROOT / 'cases.json').read_text())
FS = 500000
MODES = {'preview': 0, 'decimate': 1, 'all': 2}


def choose_bin(amps, hz, fs):
    pos = hz * 128 / fs
    candidates = {max(1, min(64, math.floor(pos))), max(1, min(64, math.ceil(pos)))}
    return max(sorted(candidates), key=lambda k: amps[k])


def gain(hz, fs, q):
    if not q:
        return 1.0
    a = q / 32768
    return a / math.hypot(a, 2 * math.sqrt(1-a) * math.sin(math.pi * hz / fs))


def analyze(frames, tones, q=0, diagnostic=False):
    medians = []
    passed = True
    for tone in tones:
        hz = tone['hz']
        ref = tone['counts'] * gain(hz, FS, q)
        data = [(choose_bin(a, hz, f['fs']), f['fs'], a) for _, f, a in frames]
        vals = [a[k] for k, _, a in data]
        peaks = [(k == 64 or a[k] >= a[k+1]) and a[k] >= a[k-1] for k, _, a in data]
        errors = [100 * (v-ref)/ref for v in vals]
        ferr = [abs(k*fs/128-hz)/(fs/128) for k, fs, _ in data]
        medians.append(statistics.median(vals))
        eligible = not diagnostic and ref >= 10
        ok = max(map(abs, errors)) <= 10 and max(ferr) <= 1 and all(peaks)
        passed &= ok if eligible else True
        label = ('PASS' if ok else 'FAIL') if eligible else 'DIAGNOSTIC (off-bin or <10 expected counts)'
        print(f'{hz:.2f} Hz | expected {ref:.2f} counts | median {medians[-1]:g} | range {min(vals)}..{max(vals)}')
        print(f'  max abs amplitude error {max(map(abs, errors)):.2f}% | max frequency error {max(ferr):.3f} bins | local peaks {sum(peaks)}/{len(vals)} | {label}')
    return medians, passed


def stream_checks(frames, mode, stride):
    fields = [f for _, f, _ in frames]
    consecutive = all((b['seq']-a['seq']) & 0xffffffff == 1 for a,b in zip(fields,fields[1:]))
    no_overrun = all(f['overruns'] == 0 for f in fields)
    ok = consecutive and no_overrun
    if mode == 2:
        matched = all(f['mode_gen'] == f['mode_pub'] for f in fields)
        print(f'All-mode generated = queued in every frame: {matched}')
        ok &= matched
    elif mode == 1:
        spacing = all((b['mode_gen']-a['mode_gen']) & 0xffffffff == stride for a,b in zip(fields,fields[1:]))
        print(f'Every-N generated-counter spacing = {stride}: {spacing}' + (' (needs >=2 frames)' if len(fields)<2 else ''))
        ok &= spacing and len(fields)>=2
    print(f'Consecutive transmitted sequences: {consecutive}; zero reported overruns: {no_overrun}')
    return ok and len(fields)>=2


def capture(ser, parser, inbox, args, cutoff, tag):
    mode = MODES[args.mode]
    stride = args.stride if mode == 1 else 1
    q = lpf_coefficient(cutoff, FS) if cutoff else 0
    cmd_id = secrets.randbelow(0xffffffff)+1
    def pump():
        parser.feed(ser.read(min(4096, max(1, ser.in_waiting))))
        if parser.fault:
            raise RuntimeError(parser.fault)
        batch = inbox[:]
        inbox.clear()
        return batch
    ser.write(make_command(cmd_id, mode, stride, cutoff, FS))
    # Wait for echoed ID and active settings. Ignore old frames while switching.
    deadline = time.monotonic()+max(15, 3*stride*128/FS)
    acknowledged = False
    while time.monotonic()<deadline and not acknowledged:
        for _, f, _ in pump():
            if f['fs'] != FS:
                raise RuntimeError(f'Firmware FS={f["fs"]}; original test suite requires {FS} Hz.')
            if f['ack'] == cmd_id:
                if f['result'] or (f['mode'], f['stride'], f['cutoff'], f['alpha']) != (mode,stride,cutoff,q):
                    raise RuntimeError(f'PSoC rejected or did not apply settings: {f}')
                acknowledged = True
    if not acknowledged:
        raise RuntimeError('No matching Stage 12 configuration acknowledgement. Check firmware, RX wiring/buffer, COM port and baud.')
    # Allow at least 12 filter time constants and drain prior/transition data.
    settle = max(0.5, 12/(FS*(q/32768))) if q else 0.5
    end = time.monotonic()+settle
    while time.monotonic()<end:
        pump()
    counters = (parser.missing, parser.invalid, parser.resets)
    start = time.monotonic()
    frames = []
    while time.monotonic()-start<args.seconds:
        for item in pump():
            _, f, _ = item
            if (f['ack'], f['result'], f['fs'], f['mode'], f['stride'], f['cutoff'], f['alpha']) != (cmd_id,0,FS,mode,stride,cutoff,q):
                raise RuntimeError('Configuration changed or board reset during capture; rerun test.')
            frames.append(item)
    if not frames:
        raise RuntimeError('No valid spectrum frames during capture; increase --seconds for large N.')
    missing, invalid, resets = [a-b for a,b in zip((parser.missing,parser.invalid,parser.resets),counters)]
    print(f'\n{tag}: {len(frames)} valid frames; missing={missing}; invalid={invalid}; resets/repeats={resets}')
    print(f'LPF requested {cutoff} Hz; Q15={q}; effective {actual_cutoff(q,FS):.3f} Hz')
    f = frames[-1][1]
    if f['count'] and f['period']:
        rate=f['cpu']*f['count']/f['period']
        print(f'On-device FFT rate {rate:.2f}/s; DSP mean {f["dsp"]*1e6/(f["cpu"]*f["count"]):.2f} us; score {FS*rate:,.0f}')
    else:
        print('On-device performance batch not yet available; use longer capture for low-rate modes.')
    # Host frame arrival time is not the FFT generation rate.
    if len(frames)>1 and frames[-1][0]>frames[0][0]:
        print(f'Observed host receive rate {(len(frames)-1)/(frames[-1][0]-frames[0][0]):.2f}/s')
    print(f'Lifetime raw skips={f["skipped"]}; current mode FFTs={f["mode_gen"]}; queued={f["mode_pub"]}')
    out = Path(f'{args.case}_{tag}_{time.time_ns()}.csv')
    with out.open('x',newline='',encoding='utf-8') as fp:
        w=csv.writer(fp)
        w.writerow(['host_unix_time',*FIELD_NAMES,*[f'bin_{k}' for k in range(65)]])
        for t, f, a in frames:
            w.writerow([f'{t:.6f}',*(f[k] for k in FIELD_NAMES),*a])
    print('Saved:',out)
    stream_ok=stream_checks(frames,mode,stride) and not (missing or invalid or resets)
    print('Stream integrity:', 'PASS' if stream_ok else 'FAIL / insufficient frames')
    return frames,q,stream_ok


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--port',required=True)
    p.add_argument('--baud',type=int,default=115200)
    p.add_argument('--case',choices=CASES,required=True)
    p.add_argument('--seconds',type=float,default=10,help='Capture duration per phase')
    p.add_argument('--cutoff',type=int,default=0,help='Positive Hz: capture LPF OFF, then ON at this cutoff')
    p.add_argument('--mode',choices=MODES,default='preview')
    p.add_argument('--stride',type=int,default=100,help='N for decimate mode')
    p.add_argument('--vpp-mv',type=float,nargs='+',help='Independently measured per-tone Vpp in mV, in listed order (0.5 mV ADC LSB).')
    args=p.parse_args()
    if not math.isfinite(args.seconds) or args.seconds<=0 or args.baud<=0:
        p.error('Positive finite duration and positive baud required')
    if not 0<=args.cutoff<FS/2:
        p.error('Cutoff must be 0 (off) or positive and below 250000 Hz')
    if args.mode=='decimate' and not 2<=args.stride<=10000:
        p.error('N must be 2..10000; use --mode all for N=1')
    if args.cutoff:
        try: lpf_coefficient(args.cutoff,FS)
        except ValueError as e: p.error(str(e))
    tones=CASES[args.case]['tones']
    if args.vpp_mv is not None:
        if len(args.vpp_mv)!=len(tones) or any(not math.isfinite(v) or v<=0 for v in args.vpp_mv):
            p.error('Provide one positive finite Vpp per tone')
        tones=[dict(t,counts=v) for t,v in zip(tones,args.vpp_mv)]
    import serial
    inbox=[]
    parser=FrameParser(lambda f,a: inbox.append((time.time(),f,a)))
    print('Reference:', 'independently measured Vpp' if args.vpp_mv is not None else 'nominal DAC amplitude (not independent analog calibration)')
    diagnostic=args.case=='O1'
    try:
        with serial.Serial(args.port,args.baud,timeout=0.1,write_timeout=1) as ser:
            # Establish protocol and FS before issuing commands.
            until=time.monotonic()+10
            while parser.latest is None and time.monotonic()<until:
                parser.feed(ser.read(min(4096,max(1,ser.in_waiting))))
                if parser.fault: raise RuntimeError(parser.fault)
            if parser.latest is None:
                raise RuntimeError(f'No valid Stage 12 frames; invalid={parser.invalid}. Check COM/baud and firmware version.')
            if parser.latest[0]['fs']!=FS:
                raise RuntimeError(f'Firmware FS is not {FS} Hz; use 500 kSPS for these waveform cases.')
            inbox.clear()
            raw,_,stream_ok=capture(ser,parser,inbox,args,0,'raw')
            before,amp_ok=analyze(raw,tones,diagnostic=diagnostic)
            passed=stream_ok and amp_ok
            if args.cutoff:
                filtered,q,stream_ok=capture(ser,parser,inbox,args,args.cutoff,'lpf')
                after,amp_ok=analyze(filtered,tones,q,diagnostic)
                passed &= stream_ok and amp_ok
                print('\nMeasured LPF attenuation versus unfiltered capture:')
                for t,a,b in zip(tones,before,after):
                    expected=gain(t['hz'],FS,q)
                    measured=b/a if a else None
                    if measured is None:
                        print(f'{t["hz"]:.2f} Hz: no measurable baseline; diagnostic only'); continue
                    error=100*abs(measured/expected-1)
                    eligible=not diagnostic and a*expected>=10
                    ok=error<=10
                    if eligible: passed &= ok
                    print(f'{t["hz"]:.2f} Hz: expected {expected*100:.2f}%, measured {measured*100:.2f}%, relative error {error:.2f}% | '+(('PASS' if ok else 'FAIL') if eligible else 'DIAGNOSTIC'))
    except (RuntimeError,serial.SerialException,OSError) as exc:
        p.exit(1,f'ERROR: {exc}\n')
    if diagnostic: print('O1 is an off-bin leakage diagnostic, not an amplitude acceptance test.')
    print('Overall:', ('PASS (eligible checks)' if passed else 'FAIL') if not diagnostic else ('DIAGNOSTIC: stream checks passed' if passed else 'DIAGNOSTIC: stream checks failed'))
    print('Board remains in the last requested configuration; reset or use dashboard to change it.')
    return 0 if passed else 1

if __name__=='__main__':
    raise SystemExit(main())
