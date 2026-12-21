"""Run the two camera inset probes on the private S1 viewer, without a scanner."""
import os, shutil, subprocess, sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
app = root / 'app-s1-safe'
stage = root / 'build/tdr/probes'
audit = root / 'tests/audit/tdr'
env = dict(os.environ, PATH=str(app)+';'+os.environ['PATH'],
           QT_PLUGIN_PATH=str(app / 'plugins'), QT_QPA_GENERIC_PLUGINS='scanrgb',
           GALLIUM_DRIVER='llvmpipe', LP_NUM_THREADS='6', QT_OPENGL='software',
           QT_OPENGL_DLL=str(app / 'opengl32.dll'), QSG_RHI_PREFER_SOFTWARE_RENDERER='1',
           BAMBU_S1_SCREEN_STATS='1')
for place in ('build/coverage-s1','build/s1-screen','tests/audit/interfaces'):
    (stage/place).mkdir(parents=True, exist_ok=True)
audit.mkdir(parents=True,exist_ok=True)
for name, probe, decoder in [('depth','coverage-s1','s1_depth_decode.py'),
                              ('rgb','s1-screen','rgb_retest.py')]:
    binary = stage / 'scan-rgb-probe.exe'
    shutil.copy2(root / 'build' / probe / binary.name, binary)
    script = stage / 'tests' / decoder
    shutil.copy2(root / 'tests' / decoder, script)
    log = audit / ('safe-'+name+'.log')
    for cmd in ([str(binary)], [sys.executable,str(script),'--verify']):
        with log.open('wb' if len(cmd)==1 else 'ab') as stream:
            subprocess.run(cmd, cwd=stage, env=env if len(cmd)==1 else None,
                           stdout=stream, stderr=subprocess.STDOUT, timeout=45, check=True)
    print(log.read_text(errors='replace')[-1000:], flush=True)
