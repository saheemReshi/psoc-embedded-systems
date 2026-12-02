import json, math
from pathlib import Path
P=Path(__file__).resolve().parent
cases={
 'S1': (32,[(1,100)]), 'S2': (32,[(2,100)]), 'S3': (32,[(2,50)]), 'S4': (32,[(2,25)]), 'S5': (32,[(4,100)]),
 'M1': (32,[(1,75),(3,40)]), 'M2': (32,[(1,50),(3,35),(5,20)]), 'O1': (64,[(3,100)])}
manifest={}
for name,(length,tones) in cases.items():
    codes=[round(128+sum(a*math.sin(2*math.pi*k*n/length) for k,a in tones)) for n in range(length)]
    assert min(codes)>=0 and max(codes)<=255
    (P/f'{name}.csv').write_text(','.join(map(str,codes))+'\n')
    manifest[name]={'samples':length,'tones':[{'hz':125000*k/length,'counts':8*a} for k,a in tones]}
(P/'cases.json').write_text(json.dumps(manifest,indent=2)+'\n')
