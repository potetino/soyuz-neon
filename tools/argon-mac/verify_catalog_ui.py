"""Exercise the macOS app model and its sheets against NeonBTL on loopback."""
from pathlib import Path
from tempfile import TemporaryDirectory
import json, os, subprocess, time
from verify import LEGACY, Verify, ROOT, digest
from verify_layout import LayoutNeon, ask, dnfs2
from verify_catalog import inspect_list

base = ROOT/'build/argon-catalog'
release = ROOT/'release/neodia-0.6-catalog'
harness = ROOT/'build/network12/model/neonh'
app = ROOT/'build/argon-mac/Test.app/Contents/MacOS/ArgonTransfer'
with TemporaryDirectory(dir=base) as tmp:
    work = Path(tmp)
    v = Verify(release, work/'emulator')
    w, hd, fd = v.images('guest')
    files = dnfs2.contents(hd)[1]
    before = digest(hd)
    with LayoutNeon(w,hd,fd,extra=('-argon',),harness=harness,rom=LEGACY) as n:
        v.boot(n)
        ask(v,n,'Запусти Аргон','АРГОН найдена.')
        proc = subprocess.Popen([app],env=dict(os.environ,SMOKE_DIR=tmp,ARGON_CATALOG_TEST='1'))
        try:
            for num, reply in enumerate(('Каталог отправлен.', 'Файл отправлен.')):
                path = work/str(num)
                for _ in range(600):
                    if path.exists(): break
                    assert proc.poll() is None,proc.returncode
                    time.sleep(.1)
                cmd=path.read_text()
                assert '127.0.0.1:' in cmd
                print(cmd,flush=True)
                ask(v,n,cmd,reply,9000)
            assert proc.wait(timeout=30)==0
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait()
        assert not n.word(v.sym['_fault_pc'])
    assert digest(hd)==before
    assert (work/'ASM94INV.MOD').read_bytes()==files['USER/MUSIC/ASM94INV.MOD']
    print(inspect_list(work/'ui-catalog.json',files))
    for path in work.glob('*.png'): (base/path.name).write_bytes(path.read_bytes())
    print('UI OK', digest(hd), digest(work/'ASM94INV.MOD'))
