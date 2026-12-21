"""Decode the synthetic S1 preview stream and check it against pre-encoder luma."""
from pathlib import Path
import subprocess
import numpy as np

stage = Path(__file__).resolve().parents[1] / 'build/coverage-s1'
ref = np.fromfile(stage / 'expected-y.bin', dtype='u1').reshape(48,960,640)
raw = subprocess.check_output(['ffmpeg','-v','error','-threads','2','-i',str(stage/'depth.h264'),
                               '-vsync','0','-pix_fmt','yuv420p','-f','rawvideo','pipe:1'],timeout=30)
got = np.frombuffer(raw,dtype='u1').reshape(-1,1440,640)[:,:960]
print('input',len(ref),'decoded',len(got),'tail not seen',len(ref)-len(got))
assert 44 <= len(got) <= 48
def marker(frame):
    y,x = np.where(frame[80:116,18:174]>155)
    assert 320 < len(x) < 470
    return x.mean()
expected = np.array([marker(f) for f in ref])
found = np.array([marker(f) for f in got])
offset = np.abs(expected[:len(got)]-found)
print('marker x max error in pixels',round(offset.max(),3))
assert np.all(np.diff(found)>0) and offset.max()<1
bg = got[:,300:850,200:600].astype('f4')
print('background max luma delta',abs(bg-42).max())
assert np.abs(bg-42).max()<=3
for i in range(4):
    sl=np.s_[i*12:(i+1)*12,138:264,25:170]
    a=ref[:len(got)][sl].astype('f4')
    b=got[sl].astype('f4')
    contrast=[]
    for x,y in zip(a,b):
        assert (x>40).any() and (x<30).any()
        contrast.append(float(y[x>40].mean()-y[x<30].mean()))
    print('line width',i+1,'frames',len(a),'minimum mean contrast',round(min(contrast),3),'MAE',round(float(abs(a-b).mean()),3))
    assert min(contrast)>15
print('PASS decoded prefix, moving square, simulated 1-4 px stripes and background')
