"""Isolated SKEncoder test with a synthetic moving NV12 bar. Does not communicate with S1."""
import os, ctypes as c, time, threading, argparse, subprocess, json, re, collections, statistics
from pathlib import Path
root=Path(__file__).resolve().parents[1]
import sys
safe='--safe' in sys.argv
is_test=safe or '--s1' in sys.argv
app=root/('app-s1-safe' if safe else 'app-s1' if is_test else 'app')
if is_test:os.environ['BAMBU_S1_SCREEN_STATS']='1'
out=root/('tests/audit/tdr' if safe else 'tests/audit/s1-live')
out.mkdir(exist_ok=True,parents=True)
dlls=os.add_dll_directory(str(app))
c.windll.kernel32.SetErrorMode(0x8003)
lib=c.WinDLL(str(app/'SKEncoder.dll'))
P,I,R,S=c.c_void_p,c.c_int,c.POINTER,c.c_size_t
def api(name,ret,*args):
    op=getattr(lib,'SKEncoder'+name)
    op.argtypes=args
    op.restype=ret
    return op
best=api('CreateBestType',I)
create=api('Create',P,I)
destroy=api('Destroy',None,P)
op=api('Open',I,P)
send=api('SendNv12Frame',I,P,P,I,I)
recv=api('GetPacket',c.c_bool,P,R(P),R(S),R(I),R(I),R(I))
def info(ctx):
    n=S.from_address(ctx+24).value
    cap=S.from_address(ctx+32).value
    return c.string_at(ctx+8,n).decode('ascii','replace') if 0<n<16 and cap==15 else 'unknown'
parser=argparse.ArgumentParser()
parser.add_argument('--paced',action='store_true',help='Avoid catch-up bursts after a slow frame')
parser.add_argument('--rejoin',action='store_true',help='Start a fresh decoder mid-stream and compare all recovered pixels')
parser.add_argument('--cloud',action='store_true',help='Render a synthetic moving point field plus a timing bar')
parser.add_argument('--s1',action='store_true')
parser.add_argument('--safe',action='store_true',help='Run against the private S1 software viewer installation')
parser.add_argument('--probe',action='store_true')
parser.add_argument('--encoder',type=int,default=-1)
parser.add_argument('--width',type=int,default=640)
parser.add_argument('--height',type=int,default=480)
parser.add_argument('--fps',type=int,default=24)
parser.add_argument('--frames',type=int,default=60)
args=parser.parse_args()
if args.safe and (args.encoder!=-1 or not args.rejoin or not args.paced):
    parser.error('safe regression requires default encoder, --rejoin and --paced')
preferred=best()
print('selected',preferred,flush=True)
if args.probe:
    for k in range(5):
        ctx=create(k)
        if not ctx:continue
        print(k,info(ctx),flush=True)
        destroy(ctx)
    raise SystemExit(0)

import numpy as np
k=args.encoder if args.encoder>=0 else preferred
w,h,n=args.width,args.height,args.frames
assert k in (0,3) and 128<=w<=1920 and 128<=h<=1920 and not(w%2 or h%2)
assert 1<=n<=600 and 1<=args.fps<=60 and n*w*h<=200000000
ctx=create(k)
assert ctx
encoder=info(ctx)
rc=op(ctx)
print('open',encoder,rc,flush=True)
if rc<0:
    destroy(ctx)
    raise SystemExit(2)
clock=time.perf_counter
received=[];sent=[];results=[];stop=threading.Event()
def drain():
    p=P();size=S();a=I();b=I();d=I()
    while True:
        if recv(ctx,c.byref(p),c.byref(size),c.byref(a),c.byref(b),c.byref(d)):
            now=clock()
            if not p.value or not 0<size.value<16*1024*1024:raise ValueError('invalid packet')
            received.append((now,c.string_at(p,size.value),a.value,b.value,d.value))
        elif stop.is_set():
            return
        else:
            time.sleep(.001)
if args.cloud:
    rng=np.random.default_rng(54321)
    dots=min(w*h//22,60000)
    dx,dy,dz=rng.standard_normal((3,dots)).astype(np.float32)
    mag=np.maximum(.001,np.sqrt(dx*dx+dy*dy+dz*dz))
    dx/=mag;dy/=mag;dz/=mag
    lum=(150+75*dz).astype(np.uint8)
def pattern(i):
    f=np.full((h*3//2,w),128,np.uint8)
    f[:h,:]=42
    if args.cloud:
        t=i*.013
        px=(w*.53+(dx*np.cos(t)+dz*np.sin(t))*(w*.28)).astype(np.int32)
        py=(h*.53+dy*h*.31+np.sin(t*3)*h*.03).astype(np.int32)
        for ax,ay in ((0,0),(0,1),(1,0),(1,1)):f[py+ay,px+ax]=lum
        f[h//2-12:h//2+12,:]=42
    x=(i*7)%(w-70)
    f[h//5:h*4//5,x:x+64]=220
    f[h//8:h//6,:]=95+i%120
    return f
frames=[pattern(i) for i in range(n)]
drain_errors=[]
threading.excepthook=lambda event: drain_errors.append(str(event.exc_value))
pump=threading.Thread(target=drain,daemon=True)
pump.start()
cpu0=time.process_time()
t0=clock()
for i,f in enumerate(frames):
    due=sent[-1]+1/args.fps if args.paced and sent else t0+i/args.fps
    time.sleep(max(0,due-clock()))
    sent.append(clock())
    results.append(send(ctx,f.ctypes.data,w,h))
cpu_sec=time.process_time()-cpu0
elapsed=clock()-t0
time.sleep(.5)
stop.set()
pump.join(2)
if pump.is_alive():os._exit(3)
if drain_errors:raise RuntimeError(drain_errors)
destroy(ctx)
print('sent',collections.Counter(results),'packets',len(received),'first meta',received[0][2:] if received else None,flush=True)
if not received:raise SystemExit(4)
raw=b''.join(t[1] for t in received)
name=('stock-' if os.getenv('BAMBU_S1_TEST_AMF') else '')+('s1-' if is_test else '')+f'{encoder}-{w}x{h}-{args.fps}fps-{n}'+('-paced' if args.paced else '')+('-cloud' if args.cloud else '')
nal=collections.Counter(b[0]&31 for b in re.split(b'\x00\x00\x00?\x01',raw) if b)
probe=subprocess.run(['ffprobe','-v','error','-f','h264','-show_entries','stream=codec_name,profile,width,height,level,pix_fmt,has_b_frames','-of','json','pipe:0'],input=raw,capture_output=True,timeout=12,check=True)
fmt=json.loads(probe.stdout)['streams'][0]
decoded=subprocess.run(['ffmpeg','-v','error','-threads','2','-f','h264','-i','pipe:0','-vsync','0','-pix_fmt','yuv420p','-f','rawvideo','pipe:1'],input=raw,capture_output=True,timeout=16,check=True)
imgs=np.frombuffer(decoded.stdout,dtype=np.uint8).reshape(-1,fmt['height']*3//2,fmt['width'])[:,:fmt['height'],:]
positions=[int(np.argmax(line>160)) if np.any(line>160) else -1 for line in imgs[:,fmt['height']//2,:]]
lat=[round((t[0]-start)*1000,2) for t,start in zip(received,sent)]
match=bool(len(imgs)==n and all(abs(x-((i*7)%(w-70)))<=2 for i,x in enumerate(positions)))
idr=[i for i,t in enumerate(received) if any(b and (b[0]&31)==5 for b in re.split(b'\x00\x00\x00?\x01',t[1]))]
indices=[next((i for i in range(n) if abs(x-((i*7)%(w-70)))<=2),-1) for x in positions]
# A decoder joining after the first packet must get a fresh SPS/PPS and IDR.
late=subprocess.run(['ffmpeg','-v','error','-threads','2','-f','h264','-i','pipe:0','-vsync','0','-f','framemd5','pipe:1'],input=raw[len(received[0][1]):],capture_output=True,timeout=20)
late_frames=sum(1 for line in late.stdout.splitlines() if line.startswith(b'0,'))
prefix=bool(len(imgs)>0 and all(abs(x-((i*7)%(w-70)))<=2 for i,x in enumerate(positions)))
mid={}
if args.rejoin:
    cut=len(received)//2+2
    stream=b''.join(pkt[1] for pkt in received[cut:])
    midstream=subprocess.run(['ffmpeg','-v','error','-threads','2','-f','h264','-i','pipe:0','-vsync','0','-pix_fmt','yuv420p','-f','rawvideo','pipe:1'],input=stream,capture_output=True,timeout=20)
    first=next((j for j in idr if j>=cut),None)
    size=fmt['height']*fmt['width']*3//2
    mid=dict(start_packet=cut,next_idr=first,decoded=len(midstream.stdout)//size,
        pixel_match=(midstream.stdout==decoded.stdout[first*size:] and len(midstream.stdout)>0) if first is not None else None)
report=dict(rejoin=mid,pattern='cloud' if args.cloud else 'bar',actual_fps=round((n-1)/elapsed,2),encoder_cpu_cores=round(cpu_sec/elapsed,3),mbps=round(len(raw)*8/elapsed/1e6,3),p95_packet_ms=round(float(np.percentile(lat,95)),2) if prefix else None,app=app.name,process=os.getpid(),after_loss_decoded=late_frames,after_loss_error=late.stderr.decode(errors="replace").splitlines()[:1],contiguous_prefix=prefix,idr_packets=idr,missing=[i for i in range(n) if i not in indices] if n*7<w-70 else None,selected=preferred,encoder=encoder,input=[w,h],fps=args.fps,frames=n,send_rc=dict(collections.Counter(results)),packets=len(received),decoded=len(imgs),format=fmt,bytes=len(raw),nal=dict(nal),first_packet_ms=lat[0],median_packet_ms=statistics.median(lat) if prefix else None,decoding_errors=decoded.stderr.decode(errors='replace')[:220],blank_frames=positions.count(-1),positions_match=match,distinct_positions=len(set(positions)),positions=positions)
(out/(name+'.json')).write_text(json.dumps(report,indent=2))
del report['positions']
print(json.dumps(report))
if not prefix or any(x<0 for x in results) or decoded.stderr or fmt['width']!=w or fmt['height']!=h:raise SystemExit(5)
if is_test and not os.getenv('BAMBU_S1_TEST_AMF') and args.encoder<0:
    if os.getenv('BAMBU_S1_TEST_SOFTWARE'):
        if k!=0 or not match or (n>30 and late_frames<n-30):raise SystemExit(6)
    else:
        if args.rejoin and mid['pixel_match'] is not True:raise SystemExit(8)
        if k!=3 or len(imgs)<n-4 or len(imgs)>n or idr!=list(range(0,len(imgs),15)) or late_frames!=max(0,len(imgs)-15):raise SystemExit(7)
