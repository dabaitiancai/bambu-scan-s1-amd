"""Generate the exact MSVC 10.8 ABI base classes and forward unrelated exports."""
import re,hashlib,json,shutil,sys
from pathlib import Path
root=Path(__file__).resolve().parents[2]
cache_dir=Path(sys.argv[1])
import pefile
build=root/'build'
stage=build/'mgx-test'
stage.mkdir(exist_ok=True)
app=root/'app'
dst=root/'runtime/mgx'
dst.mkdir(parents=True,exist_ok=True)
def sha(f):
    h=hashlib.sha256()
    with f.open('rb') as b:
        for buf in iter(lambda:b.read(2**20),b''):h.update(buf)
    return h.hexdigest()
def require(f,h):
    if sha(f)!=h.lower():raise ValueError('Unexpected file '+str(f))
orig=app/'bambu_nvinfer.dll'
if not orig.exists():orig=app/'nvinfer_10.dll'
require(orig,'477656F5D9C8D4DD70D07C1FF3A28839D8A4F00F9E0781A6A9B83D58A29961A8')
require(app/'rc_super_resolution.dll','8213A3A6FF02D489A8222088AC5DDB4FA582811438A6DD52E3A8246B6CB0E87C')
if not (stage/'bambu_nvinfer.dll').exists():shutil.copyfile(orig,stage/'bambu_nvinfer.dll')
require(stage/'bambu_nvinfer.dll',sha(orig))
p=pefile.PE(str(orig),fast_load=True)
p.parse_data_directories(directories=[0])
lines=['LIBRARY nvinfer_10','EXPORTS']
for sym in p.DIRECTORY_ENTRY_EXPORT.symbols:
    name=sym.name.decode()
    target='=scanCreate' if name=='createInferRuntime_INTERNAL' else '=bambu_nvinfer.'+name
    lines.append('  '+name+target+' @'+str(sym.ordinal))
(stage/'exports.inc').write_text(''.join('#pragma comment(linker, "/EXPORT:'+s.strip().replace(' @',',@')+'")\n' for s in lines[2:]))
h=(build/'trt108/NvInferImpl.h').read_text(encoding='utf-8')
out=[]
for k in ('VRuntime','VCudaEngine','VExecutionContext'):
    body=h.split('class '+k+' : public VRoot')[1].split('};')[0]
    out.append('struct '+k+'Base: apiv::'+k+' {')
    body=re.sub(r'//.*','',body)
    for sig in re.findall(r'virtual\s+([^;]+?)\s*=\s*0\s*;',body):
        ret='return {};'
        if re.match(r'void \w+\(',sig):ret=''
        if '&' in sig.split('(')[0]:continue
        out.append('  '+' '.join(sig.split())+' override { '+ret+' }')
    out.append('};')
(stage/'api.inc').write_text('\n'.join(out)+'\n')
cache=json.loads((Path(__file__).with_name('cache.json')).read_text())
out=[]
for g in (1,2):
    for s in (32,128,512):
        f=cache_dir/f'G{g}-{s}.mxr'
        if not f.exists():raise FileNotFoundError(f)
        key=f'G{g}-{s}'
        require(f,cache[key])
        target=dst/(key+'.mxr')
        h=sha(f)
        if not target.exists() or sha(target)!=h:shutil.copyfile(f,target)
        require(target,h)
        out.append('    {' + str(g)+','+str(s)+',"'+h+'"},')
(stage/'hashes.inc').write_text('\n'.join(out)+'\n')
print('build input verified')
