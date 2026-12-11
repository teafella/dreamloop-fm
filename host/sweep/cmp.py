import struct, array, math, sys
N=66150
def load(p):
    f=open(p,'rb'); n=struct.unpack('i',f.read(4))[0]
    for i in range(n):
        name=f.read(16).split(b'\0')[0].decode('latin1'); m=struct.unpack('ii',f.read(8)); a=array.array('f'); a.fromfile(f,N); yield i,name,m,a
def rms(a): return math.sqrt(sum(x*x for x in a)/len(a))
def kind(m):
    return {0:'classic',1:'classic',2:'classic',3:'synth',4:'engine',6:'lxr'}.get(m[0],'?')
rows=[]
for (i,n,m,a),(_,_,_,b) in zip(load(sys.argv[1]),load(sys.argv[2])):
    k=kind(m)
    if k=='engine' and m[1]==23: k='acid'
    same = a==b
    ra,rb=rms(a),rms(b)
    # level difference and short-time envelope difference
    W=441; ea=[rms(a[j:j+W]) for j in range(0,N,W)]; eb=[rms(b[j:j+W]) for j in range(0,N,W)]
    ed=sum(abs(x-y) for x,y in zip(ea,eb))/max(sum(ea),1e-9)
    db=20*math.log10((rb+1e-9)/(ra+1e-9))
    rows.append((k,n,same,db,ed,ra,rb,i))
from collections import defaultdict
g=defaultdict(list)
for r in rows: g[r[0]].append(r)
for k,v in g.items():
    d=[r for r in v if not r[2]]
    print(f"{k:8s} {len(v):3d} presets, identical {len(v)-len(d):3d}", end='')
    if d:
        ds=sorted(abs(r[3]) for r in d); es=sorted(r[4] for r in d)
        print(f"; level change median {ds[len(ds)//2]:.1f} dB max {ds[-1]:.1f}; envelope difference median {es[len(es)//2]*100:.0f}% max {es[-1]*100:.0f}%")
        for r in sorted(d,key=lambda r:-(abs(r[3])/3+r[4]))[:6]: print(f"      {r[7]:3d} {r[1]:12s} {r[3]:+.1f} dB, env {r[4]*100:.0f}%  rms {r[5]:.4f} -> {r[6]:.4f}")
    else: print()
