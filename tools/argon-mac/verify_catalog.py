"""Compare the actual guest's TCP catalog with independent DNFS v2 reads."""
import argparse
from pathlib import Path
from tempfile import TemporaryDirectory
import json, subprocess, hashlib
from verify import Verify, LEGACY, digest, ROOT
from verify_layout import LayoutNeon, ask, close, dnfs2
from verify_fd1_boot import screenshot


def inspect_list(path, expected):
    rows = json.loads(path.read_text())
    actual = {item['path']: (None if item['directory'] else item['size']) for item in rows}
    wanted = {'/' + k: None if body is None else len(body) for k, body in expected.items()}
    assert len(rows) == len(wanted) and actual == wanted, (actual.items() ^ wanted.items())
    return dict(files=sum(v is not None for v in actual.values()), folders=sum(v is None for v in actual.values()))


def verify(opts, work):
    v = Verify(opts.release, work)
    w, image, fd = v.images('guest')
    expected = dnfs2.contents(image)[1]
    # Files absent from the packaged catalog, including a repeated basename,
    # a directory without children and an empty file.
    added = {'USER': None, 'USER/DOCS': None, 'USER/DOCS/ЁЖ': None,
             'USER/DOCS/ЁЖ/ПУСТО': None, 'USER/DOCS/ЁЖ/ПУСТО.ТКС': b'',
             'USER/DOCS/ЁЖ/README.TXT': bytes(range(256))*2 + b'!'}
    info = dnfs2.inspect(image)
    with image.open('r+b') as disk:
        dnfs2.add_entries(disk, info, added)
    expected.update(added)
    before = digest(image)
    report = dict(release=digest(opts.release/'NEODIA.img'), harness=digest(opts.harness),
                  ram=opts.ram, commands=[])
    with LayoutNeon(w, image, fd, ram=opts.ram, extra=('-argon',), harness=opts.harness, rom=LEGACY) as n:
        v.boot(n, opts.ram)
        ask(v,n,'Запусти Аргон','АРГОН найдена.')
        def exchange(mode, path, wanted, name='CAT', size=0, short=False):
            proc = subprocess.Popen([opts.probe,mode,path,name,str(size)],stdout=subprocess.PIPE,text=True)
            try:
                cmd = proc.stdout.readline().strip()
                assert '127.0.0.1:' in cmd, cmd
                if short: cmd = cmd.replace('Каталог ', 'dir ')
                print(cmd, flush=True)
                start = n.frames
                ask(v,n,cmd,wanted,12000)
                out = proc.communicate(timeout=5)[0]
                assert proc.returncode == 0 and out.startswith('OK'), out
                print(out.strip(),flush=True)
                report['commands'].append(dict(command=cmd,frames=n.frames-start,reply=out.strip()))
                assert not n.word(v.sym['_fault_pc'])
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait()
        exchange('catalog',work/'before.json','Каталог отправлен.')
        report['before'] = inspect_list(work/'before.json',expected)
        assert digest(image)==before, 'Listing modified the disk'
        screenshot(n,w,opts.out/'catalog.png')
        data=bytes(range(256))*2+b'!'
        src=work/'payload.bin'
        src.write_bytes(data)
        exchange('send',src,'Файл принят в NET/SHARE','ТЕСТ.БИН',len(data))
        expected['NET/SHARE/ТЕСТ.БИН']=data
        exchange('catalog',work/'after.json','Каталог отправлен.',short=True)
        report['after']=inspect_list(work/'after.json',expected)
        rows = json.loads((work/'after.json').read_text())
        for name in ('/NET/SHARE/ТЕСТ.БИН','/USER/DOCS/ЁЖ/README.TXT','/USER/MUSIC/ASM94INV.MOD'):
            item = next(entry for entry in rows if entry['path'] == name)
            exchange('receive',work,'Файл отправлен.',item['path'],item['size'])
            assert (work/name.split('/')[-1]).read_bytes()==expected[name[1:]]
        v.measure_stack(n,'argon_catalog')
        report['stack']=v.stacks
        close(v,n)
    assert dnfs2.contents(image)[1]==expected
    (opts.out/'catalog.json').write_bytes((work/'after.json').read_bytes())
    (opts.out/'results.json').write_text(json.dumps(report,indent=2,ensure_ascii=False)+'\n')
    print('OK',report['before'],report['after'],v.stacks)


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--ram',type=int,default=2048)
    for key,default in [('release','release/neodia-0.6-catalog'), ('harness','build/network12/model/neonh'),
                        ('probe','build/argon-catalog/probe'), ('out','build/argon-catalog/verification')]:
        parser.add_argument('--'+key,type=Path,default=ROOT/default)
    opts=parser.parse_args()
    opts.out.mkdir(exist_ok=True,parents=True)
    with TemporaryDirectory(dir=opts.out.resolve()) as folder:
        verify(opts,Path(folder))
