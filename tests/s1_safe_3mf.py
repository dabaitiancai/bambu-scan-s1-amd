"""Local lib3mf component round-trip and independent geometry checks for S1.
Uses synthetic fixtures only. Does not launch Studio or make printer requests.
"""
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile, ZIP_DEFLATED
import ctypes as c, os, json, xml.etree.ElementTree as ET, sys
from collections import Counter
import numpy as np

root = Path(__file__).resolve().parents[1]
app = root/'app-s1-safe'
directory = root/'build/tdr/三维复验'
audit = root/'tests/audit/tdr'
directory.mkdir(parents=True,exist_ok=True)
audit.mkdir(parents=True,exist_ok=True)
directory_cookie = os.add_dll_directory(str(app))
lib = c.CDLL(str(app/'lib3mf.dll'))
ptr,u32 = c.c_void_p,c.c_uint32
def call(function,*args):
    fn=getattr(lib,'lib3mf_'+function)
    code=fn(*args)
    if code: raise RuntimeError(f'{function}: {code}')
def handle(function,*args):
    dest=ptr()
    call(function,*args,c.byref(dest))
    if not dest.value:raise ValueError(function)
    return dest
def value(function,obj,ty=u32):
    dest=ty()
    call(function,obj,c.byref(dest))
    return dest.value
version=[u32() for _ in range(3)]
call('getlibraryversion',*[c.byref(y) for y in version])
print('lib3mf','.'.join(str(y.value) for y in version),flush=True)
corners=[(0,0,0),(40,0,0),(40,30,0),(0,30,0),(0,0,20),(40,0,20),(40,30,20),(0,30,20)]
triangles=[(0,2,1),(0,3,2),(0,1,5),(0,5,4),(1,2,6),(1,6,5),(2,3,7),(2,7,6),(3,0,4),(3,4,7),(4,5,6),(4,6,7)]
def fixture(path,faces):
    vertices=''.join('<vertex x="%s" y="%s" z="%s"/>'%v for v in corners)
    geometry=''.join('<triangle v1="%s" v2="%s" v3="%s"/>'%f for f in faces)
    xml=f'<model unit="millimeter" xml:lang="en-US" xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02"><resources><object id="1" type="model"><mesh><vertices>{vertices}</vertices><triangles>{geometry}</triangles></mesh></object></resources><build><item objectid="1"/></build></model>'
    with ZipFile(path,'w',ZIP_DEFLATED) as z:
        z.writestr('[Content_Types].xml','<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/></Types>')
        z.writestr('_rels/.rels','<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Target="/3D/3dmodel.model" Id="rel0" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/></Relationships>')
        z.writestr('3D/3dmodel.model',xml)
def verify(path,closed):
    with ZipFile(path) as z:
        assert z.testzip() is None
        tree=ET.fromstring(z.read('3D/3dmodel.model'))
    assert tree.get('unit','millimeter')=='millimeter'
    vertices=np.array([[float(p.get(k)) for k in 'xyz'] for p in tree.findall('.//{*}vertex')])
    faces=np.array([[int(t.get(k)) for k in ('v1','v2','v3')] for t in tree.findall('.//{*}triangle')])
    assert len(vertices)==8 and len(faces)==(12 if closed else 10)
    assert (faces>=0).all() and (faces<8).all()
    assert np.array_equal(vertices.min(0),[0,0,0]) and np.array_equal(vertices.max(0),[40,30,20])
    item=tree.find('.//{*}build/{*}item')
    if item.get('transform'):
        assert np.array_equal(np.fromstring(item.get('transform'),sep=' '),[1,0,0,0,1,0,0,0,1,0,0,0])
    edges=Counter(tuple(sorted((a,b))) for t in faces for a,b in zip(t,np.roll(t,1)))
    assert max(edges.values())==2
    border=sum(n==1 for n in edges.values())
    assert border==(0 if closed else 4)
    a,b,d=vertices[faces].transpose(1,0,2)
    area=float(np.linalg.norm(np.cross(b-a,d-a),axis=1).sum()/2.)
    volume=float((a*np.cross(b,d)).sum()/6.) if closed else None
    assert area==(5200 if closed else 4000)
    if closed: assert volume==24000
    return dict(dimensions_mm=np.ptp(vertices,axis=0).tolist(),vertices=len(vertices),triangles=len(faces),area_mm2=area,volume_mm3=volume,boundary_edges=border)
def roundtrip(source,dest,closed):
    objects=[]
    def new(*args):
        obj=handle(*args)
        objects.append(obj)
        return obj
    try:
        model=new('createmodel')
        reader=new('model_queryreader',model,b'3mf')
        call('reader_readfromfile',reader,str(source).encode())
        warnings=value('reader_getwarningcount',reader)
        it=new('model_getmeshobjects',model)
        assert value('resourceiterator_movenext',it,c.c_bool)
        mesh=new('meshobjectiterator_getcurrentmeshobject',it)
        assert value('meshobject_getvertexcount',mesh)==8
        assert value('meshobject_gettrianglecount',mesh)==(12 if closed else 10)
        manifold=value('meshobject_ismanifoldandoriented',mesh,c.c_bool)
        assert manifold==closed
        assert not value('resourceiterator_movenext',it,c.c_bool)
        writer=new('model_querywriter',model,b'3mf')
        call('writer_writetofile',writer,str(dest).encode())
        return dict(manifold=manifold,warnings=warnings,**verify(dest,closed))
    finally:
        for obj in reversed(objects): call('release',obj)
results=[]
for closed in (True,False):
    tag='封闭' if closed else '顶面开口'
    source=directory/(tag+'-40x30x20.3mf')
    fixture(source,triangles if closed else triangles[:-2])
    verify(source,closed)
    for i in range(1,3):
        dest=directory/(tag+f'-回读{i}.3mf')
        entry=dict(model=tag,iteration=i,**roundtrip(source,dest,closed))
        print(json.dumps(entry,ensure_ascii=False),flush=True)
        results.append(entry)
        source=dest
(audit/'safe-3mf.json').write_text(json.dumps(results,indent=2,ensure_ascii=False),encoding='utf-8')
print('PASS component-only round-trip')

# Keep the test of existing destinations entirely inside a new disposable folder.
with TemporaryDirectory(dir=directory) as tmp:
    box=Path(tmp)
    src=directory/'封闭-40x30x20.3mf'
    data=src.read_bytes()
    alias=box/'同名副本.3mf'
    fixture(alias,triangles[:-2])
    assert roundtrip(src,alias,True)['triangles']==12
    assert src.read_bytes()==data
    print('PASS existing test destination replaced, original unchanged')
    target=box/'不存在'/'只读回验.3mf'
    try:
        roundtrip(src,target,True)
    except RuntimeError as error:
        assert 'writer_writetofile' in str(error) and not target.exists()
        print('PASS missing destination folder reported',error)
    else:
        raise AssertionError('missing directory did not produce an error')
    assert src.read_bytes()==data
    assert roundtrip(src,box/'再次写入.3mf',True)['volume_mm3']==24000
    print('PASS subsequent write and read after path error')
    # Stay within 255 characters per segment, exceed 260 in total.
    deep=box/('中文目录_'*24)/('测试层_'*32)
    longfile=deep/'模型.3mf'
    try:
        deep.mkdir(parents=True)
        assert len(str(longfile))>260
        assert roundtrip(src,longfile,True)['manifold']
        assert roundtrip(longfile,box/'返回.3mf',True)['volume_mm3']==24000
        print('PASS long path read and write, characters',len(str(longfile)))
    except (OSError,RuntimeError) as error:
        print('LIMIT long path',len(str(longfile)),str(error))
    assert src.read_bytes()==data
