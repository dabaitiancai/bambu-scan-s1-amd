"""Exercise an in-memory Scan preview, the actual display compositor and AMF, then decode."""
from pathlib import Path
import subprocess,os,numpy as np,shutil,sys
root=Path(__file__).resolve().parents[1]
out=root/'tests/audit/interfaces'
out.mkdir(parents=True,exist_ok=True)
if '--verify' not in sys.argv:
    test=root/'build/probe-s1/scan-rgb-probe.exe'
    test.parent.mkdir(exist_ok=True)
    shutil.copy2(root/'build/s1-screen/scan-rgb-probe.exe',test)
    env=dict(os.environ)
    env.update(PATH=str(root/'app-s1')+';'+os.environ['PATH'],QT_PLUGIN_PATH=str(root/'app-s1/plugins'),QT_QPA_GENERIC_PLUGINS='scanrgb',BAMBU_S1_SCREEN_STATS='1')
    with (out/'rgb-probe.log').open('wb') as log:
        subprocess.run([str(test)],env=env,stdout=log,stderr=subprocess.STDOUT,cwd=root,timeout=30,check=True)
data=subprocess.check_output(['ffmpeg','-v','error','-threads','2','-i',str(root/'build/s1-screen/probe.h264'),'-vsync','0','-pix_fmt','rgb24','-f','rawvideo','pipe:1'],timeout=25)
rgb=np.frombuffer(data,dtype=np.uint8).reshape(-1,480,640,3)
assert 44<=len(rgb)<=48
a=rgb[:,52:128,42:145,:].mean((1,2))
outside=rgb[:,200:380,230:530,:].mean((1,2))
labels=a.argmax(1)
expected=np.arange(len(rgb))//16
report=[f'decoded={len(rgb)} input=48',f'first R G B medians={[np.round(np.median(a[labels==i],axis=0),1).tolist() for i in range(3)]}',f'channel errors={(labels!=expected).sum()}',f'outside mean range {outside.min():.2f}..{outside.max():.2f}']
assert np.array_equal(labels,expected) and a.max(1).min()>230 and np.abs(outside-30).max()<7,report
report.append('PASS synthetic RGB inset, complete decoded sequence prefix, unchanged neutral background')
(out/'rgb-decode.txt').write_text('\n'.join(report))
print('\n'.join(report))
