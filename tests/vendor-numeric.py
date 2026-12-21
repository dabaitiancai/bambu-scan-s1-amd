"""Execute selected original Scan entry points with typed synthetic test fixtures."""
import ctypes as c,sys,hashlib,re,os,json,math
from pathlib import Path
import numpy as np
home=Path(__file__).resolve().parent
root=home.parent
native='--native' in sys.argv
symbols=re.findall(rb'\{"([^"]+)"', (root/'src/native-table.inc').read_bytes())
assert len(set(symbols))==22
if native:
 drv=c.WinDLL(str(root/'runtime/hip-driver/bin/amdhip64_7.dll'))
 ops=c.WinDLL(str(root/'build/scan-native.dll'))
 print('native HIP, without CUDA',flush=True)
else:
 drv=c.WinDLL('nvcuda.dll')
p=c.c_void_p; ref=c.byref;I=c.c_int;F=c.c_float;Q=c.c_uint64;S=c.c_size_t
def ck(x):
 if x:raise RuntimeError(x)
if native:ck(drv.hipSetDevice(0))
else:ck(drv.cuInit(0))
if not native:
 # Use the same module registration as Scan, including the bridge's PTX fixes.
 class Dim(c.Structure):
  _fields_=[('x',I),('y',I),('z',I)]
 target=root/'app-s1-safe'
 folder=os.add_dll_directory(str(target))
 rt=c.WinDLL(str(root/'build'/'blue-test'/'cudart64_12.dll'))
 rt.testFunction.restype=p
 ck(rt.cudaSetDevice(0));ck(rt.cudaFree(None))
 dlls=[c.WinDLL(str(target/(base+'.dll'))) for base in ('core_grail','recon_forte','embroidery','gemini')]
 functions={}
 for ix in range(4096):
  name=c.c_char_p()
  host=rt.testFunction(ix,ref(name))
  if not host:break
  functions[name.value]=p(host)
 assert set(symbols)<=functions.keys()
dev=[];outputs={}
def alloc(arr):
 a=np.ascontiguousarray(arr);d=p()
 if native:
  ck(drv.hipMalloc(ref(d),S(a.nbytes)))
  ck(drv.hipMemcpy(d,p(a.ctypes.data),S(a.nbytes),1))
 else:
  ck(drv.cuMemAlloc_v2(ref(d),S(a.nbytes)))
  ck(drv.cuMemcpyHtoD_v2(d,p(a.ctypes.data),S(a.nbytes)))
 dev.append(d);return d
def result(k,d,like):
 out=np.empty_like(like)
 if native:ck(drv.hipMemcpy(p(out.ctypes.data),d,S(out.nbytes),2))
 else:ck(drv.cuMemcpyDtoH_v2(p(out.ctypes.data),d,S(out.nbytes)))
 assert not np.array_equal(out,like),k+' no output'
 assert np.all(np.isfinite(out))
 outputs[k]=out;return out
def launch(src,entry,args,grid=(8,8),block=(16,16)):
 hits=[name for name in symbols if entry.encode() in name]
 assert len(hits)==1,hits

 params=(p*len(args))(*(c.addressof(a) for a in args))
 print('run',src,entry,flush=True)
 if native:
  keys=['rgb_to_hsv','rgb_to_ycrcb','whitebalance','adjust_contrast','adjust_saturation',
        'GPU_RGB2GRAY','sobel_edge','census_transform','symmetric_census','median_kernel',
        'UnpackRenderTargetKernel','ClearRenderTargetKernel','transformPointkernel']
  op=next(i for i,key in enumerate(keys) if entry.startswith(key))
  bits=16 if 'ItE' in entry or '16u' in entry else (32 if 'IjE' in entry else 8)
  ck(ops.scanOp(op,bits,params,None));ck(drv.hipDeviceSynchronize())
  return hits[0].decode()
 ck(rt.cudaLaunchKernel(functions[hits[0]],Dim(*grid,1),Dim(*block,1),params,S(0),None))
 ck(drv.cuCtxSynchronize())
 return hits[0].decode()
W=128;N=W*W;w=I(W)
u8=np.uint8;u16=np.uint16;u32=np.uint32;u64=np.uint64;f32=np.float32
idx=np.arange(N,dtype=u32)
randomized='--random' in sys.argv
rng=np.random.Generator(np.random.PCG64(9060))
rgb=((np.arange(N*3,dtype=u32)*31+np.arange(N*3,dtype=u32)//37)%251).astype(u8)
if randomized:
 rgb=rng.integers(0,256,3*N,dtype=u8)
 rgb[:18]=[0,0,0,255,255,255,255,0,0,0,255,0,0,0,255,127,127,127]
x=alloc(rgb)
for fn in ['rgb_to_hsv_kernel','rgb_to_ycrcb_kernel']:
 out=np.full(N*3,167,u8);d=alloc(out)
 k=launch('core_grail.0',fn,[x,d,w,w]);result(k,d,out)
for fn,rest in [('whitebalance_device',[F(.75),F(.5),F(1.25)]),('adjust_contrast_inplace_kernel',[F(.75)]),('adjust_saturation_inplace_kernel',[F(.35)])]:
 a=alloc(rgb);k=launch('core_grail.0',fn,[a,w,w]+rest);result(k,a,rgb)
for fn in ['GPU_RGB2GRAY']:
 out=np.full(N,167,u8);d=alloc(out)
 k=launch('recon_forte.7',fn,[x,d,w,w]);result(k,d,out)
for typ,tag in [(u8,'h'),(u16,'t'),(u32,'j')]:
 src=((idx*31+idx//7)%217).astype(typ);x=alloc(src)
 if randomized:
  src=rng.integers(0,{u8:256,u16:65536,u32:1<<22}[typ],N,dtype=typ);x=alloc(src)
 for ent,dtype in [('sobel_edge_kernel',u8),('census_transform_kernel',u64),('symmetric_census_kernel',u32)]:
  out=np.full(N,167,dtype);d=alloc(out)
  cfg={} if ent=='sobel_edge_kernel' else dict(grid=(2,8),block=(128,1))
  k=launch('recon_forte.11',ent+'I'+tag+'E',[d,x,w,w,w],**cfg);result(k,d,out)
 if tag!='j':
  for ext in (['8uE','8u_v4E'] if tag=='h' else ['16uE','16u_v2E']):
   out=np.full(N*4,167,typ);d=alloc(out)
   k=launch('recon_forte.16','median_kernel_3x3_'+ext,[x,d,w,w,w])
   a=result(k,d,out)
   assert np.all(a[N:]==167)
   outputs[k]=a[:N]
raw=(idx.astype(u64)<<32)|(idx.astype(u64)*3+7)
if randomized:raw=rng.integers(0,1<<64,N,dtype=u64)
devraw=alloc(raw);out=np.full(N,0x12345678,u32);rgba=alloc(out);depth=alloc(out)
k=launch('embroidery.0','UnpackRenderTargetKernel',[devraw,rgba,depth,w,w],(64,1),(256,1))
assert np.array_equal(result(k,rgba,out),raw.astype(u32))
assert np.array_equal(result(k+':depth',depth,out),raw>>32)
k=launch('embroidery.0','ClearRenderTargetKernel',[devraw,Q(117),I(N)],(64,1),(256,1))
assert np.all(result(k,devraw,raw)==117)
pts=((np.arange(7*N,dtype=u32)*67)%4000).astype(f32).reshape(-1,7)/128-8
if randomized:pts=rng.uniform(-30,30,(N,7)).astype(f32)
out=np.zeros_like(pts);d=alloc(out);a=.613;cs=math.cos(a);sn=math.sin(a)
mat=np.array([cs,sn,0,0,-sn,cs,0,0,0,0,1,0,2,-7,4,1],dtype=np.float64)
k=launch('gemini.0','transformPointkernel',[alloc(pts),I(N),d,alloc(mat)],(64,1),(256,1))
xyz=result(k,d,out)
expected=pts[:,1:4].astype(np.float64)@mat.reshape(4,4)[:3,:3]+mat[12:15]
assert np.max(np.abs(xyz[:,1:4]-expected))<4e-6
assert np.max(np.abs(xyz[:,4:7]-pts[:,4:7].astype(np.float64)@mat.reshape(4,4)[:3,:3]))<4e-6
outputs[k]=xyz[:,1:]
if native:
 a=np.zeros(2,dtype=f32)
 data=[alloc(np.array(x,dtype=dtype)) for x,dtype in [([0,2,3],u32),([0,1,1],u32),([2,3,4],f32),([5,7],f32),(a,f32)]]+[I(2)]
 params=(p*len(data))(*(c.addressof(x) for x in data))
 ck(ops.scanOp(13,32,params,None));ck(drv.hipDeviceSynchronize())
 assert np.array_equal(result('csr',data[4],a),[31,28])
 print('custom CSR SpMV',outputs.pop('csr'))
 assert not c.windll.kernel32.GetModuleHandleW('nvcuda.dll')
for d in dev:ck(drv.hipFree(d) if native else drv.cuMemFree_v2(d))
# Private CUDA baselines stay outside the repository. Compare each output
# against the stored type, shape and digest of its contiguous bytes.
reference=json.loads((home/'reference.json').read_text())['random' if randomized else 'default']
assert set(reference)==outputs.keys() and len(reference)==23
for key,value in outputs.items():
 item=[value.dtype.str,list(value.shape),hashlib.sha256(value.tobytes()).hexdigest()]
 if item!=reference[key]:raise AssertionError('CUDA reference mismatch: '+key)
if not native and os.environ.get('BAMBU_NATIVE_OPS')=='1':
 log=Path(os.environ['BAMBU_AMD_LOG']).read_bytes()
 for symbol in symbols:
  assert b' '+symbol+b' = 0' in log,symbol
 print('Verified all 22 HIP dispatches')
print('PASS',len(outputs),'outputs',sum(o.size for o in outputs.values()),flush=True)
