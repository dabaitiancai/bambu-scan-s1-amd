import ctypes as c, mmap,os,uuid,struct,subprocess,sys,re
from pathlib import Path
import numpy as np
def fixture(side,case=0):
    y,x=np.indices((side,side))
    if case==1:
        image=np.stack([x,y,(x+y)/2])/(side-1.)
    else:
        a=(x*13+y*17+x*y*11+case*31)%53
        image=np.stack([a/256+.25+(x>=side//2)*.25,
              a/256+.2+(y>=side//3)*.3,
              a/256+.3+(((x//4+y//4)&1)*.2)])
    return image.astype('float32')[None].copy()


root=Path(__file__).resolve().parents[1]
out=root/'build/mgx-test'
if '--compare' in sys.argv:
    peak=0.
    for g in [1,2]:
        for side in [32,128,512]:
            for case in [0,1]:
                def load(label):
                    x=np.fromfile(out/f'{label}-G{g}-{side}-{case}.bin',dtype='<f4')
                    assert x.size==3*side*side and np.isfinite(x).all()
                    return x
                peak=max(peak,float(np.max(abs(load('api')-load('worker')))))
    assert peak<1.e-5,peak
    testlog=(root/'tests/audit/tdr/mgx.log').read_text(encoding='utf-8',errors='replace')
    pid=re.search(r'pid=(\d+) loaded=',testlog).group(1)
    lines=(root/'runtime/mgx/mgx.log').read_text(encoding='utf-8',errors='replace').splitlines()
    log='\n'.join(line for line in lines if f'pid={pid} ' in line)
    assert 'inference failed' not in log and 'worker unavailable' not in log
    assert re.findall(r'factory=NAFNet[^\n]*\n[^\n]*recognized image_HQ (G[12])',log)==['G2','G1']
    assert [int(n) for n in re.findall(r'seq=(\d+)',log)]==list(range(1,267))
    print('PASS 12 API vs worker comparisons, peak',peak,'and 266 requests')
    sys.exit(0)
lib=c.WinDLL("kernel32",use_last_error=True)
lib.CreateEventW.restype=c.c_void_p
key=r"Local\BambuScanTest_"+uuid.uuid4().hex
go=c.c_void_p(lib.CreateEventW(None,0,0,key+'.go'))
done=c.c_void_p(lib.CreateEventW(None,0,0,key+'.done'))
cap=3*2048*2048*4
buf=mmap.mmap(-1,64+2*cap,tagname=key)
work=root/'runtime/mgx'
proc=subprocess.Popen([work/'scan-mgx.exe',key,str(os.getpid())],cwd=work,creationflags=0x08000000)
def wait():
    rc=lib.WaitForMultipleObjects(2,(c.c_void_p*2)(done,proc._handle),False,60000)
    vals=struct.unpack_from('8i',buf)
    assert rc==0 and vals[3]==1,(rc,proc.poll(),vals)
    return vals
wait()
def run(g,x):
    h,w=x.shape[-2:]
    struct.pack_into('8i',buf,0,g,w,h,0,0,0,0,0)
    buf[64:64+x.nbytes]=x.tobytes()
    lib.SetEvent(go)
    info=wait()
    print('worker',info,flush=True)
    y=np.ndarray(x.shape,'float32',buffer=buf,offset=64+cap).copy()
    assert np.isfinite(y).all()
    return y
for s in [32,128,512]:
    for case in [0,1]:
        x=fixture(s,case)
        x.tofile(out/f'input-{s}-{case}.bin')
        for g in [1,2]:
            y=run(g,x)
            assert y.shape==x.shape and np.max(abs(y-x))>1.e-6
            y.tofile(out/f'worker-G{g}-{s}-{case}.bin')
# Independent overlap oracle including partial tiles at both edges.
def check_tiles(h,w,rows,cols):
    x=fixture(max(w,h))[:,:,:h,:w]
    y=run(2,x)
    z=np.zeros_like(x,dtype=np.float64)
    counts=np.zeros_like(z)
    drift=0
    padded=np.pad(x,((0,0),(0,0),(0,512),(0,512)),mode='symmetric')
    def weight(pos,origins):
        k=origins.index(pos)
        a=np.ones(512)
        if k>0:
            overlap=512-pos+origins[k-1]
            a[:overlap]*=(np.arange(overlap)+.5)/overlap
        if k+1<len(origins):
            overlap=512-origins[k+1]+pos
            a[-overlap:]*=(np.arange(overlap)[::-1]+.5)/overlap
        return a
    for i in rows:
        for j in cols:
            side=128 if max(h,w)<=128 else 512
            a=padded[:,:,i:i+side,j:j+side]
            b=run(2,a)[:,:,:h-i,:w-j]
            repeat=run(2,a)[:,:,:h-i,:w-j]
            drift=max(drift,float(np.max(abs(repeat-b))))
            weights=np.outer(weight(i,rows),weight(j,cols))[:h-i,:w-j]
            z[:,:,i:i+512,j:j+512]+=b*weights
            counts[:,:,i:i+512,j:j+512]+=weights
    assert counts.min()>0
    err=np.max(abs(y-z/counts))
    print('tile_max_abs',h,w,err,'repeat_max_abs',drift,'peak',np.max(abs(y)),flush=True)
    # Compare separate FP32 GPU runs using the same tolerance as the 512px API check.
    assert max(err,drift)<1e-5
check_tiles(541,643,[0,32],[0,144])
check_tiles(257,961,[0],[0,448,464])
check_tiles(64,96,[0],[0])
struct.pack_into('i',buf,0,0)
lib.SetEvent(go)
assert proc.wait(15)==0
print('PASS')
