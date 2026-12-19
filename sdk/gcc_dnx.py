"""Build a freestanding DNX with an installed pdp11-aout GCC toolchain."""
import argparse
import os
from pathlib import Path
import re
from shutil import which
import struct
import subprocess
from tempfile import TemporaryDirectory

SDK = Path(__file__).resolve().parent


def descriptor(src, name):
    info = {}
    widths = dict(ru=36, en=36, info=54, aliases=64, version=12, needs=8)
    for line in src.read_text(encoding='utf-8-sig').splitlines():
        if not re.match(r'^\s*// *@', line):
            continue
        key, _, value = re.sub(r'^\s*// *@', '', line).partition(' ')
        value = value.lstrip(' ')
        if key not in widths or key in info or not value or len(value) > widths[key]:
            raise ValueError('Bad description: '+line)
        if any(ord(c)<32 or ord(c)==127 for c in value):
            raise ValueError('Control character')
        info[key] = value
    needs = info.get('needs','-')
    if needs == name or not re.fullmatch(r'-|[A-Z0-9_]{1,8}',needs):
        raise ValueError('Invalid dependency')
    return ('\n'.join(['APP1', name, info.get('ru',name), info.get('en',name), name+'.DNX',
                      info.get('info',name), info.get('aliases',name), 'DNX',
                      info.get('version','1.0'), needs])+'\n').encode('cp866')


def compile_gcc(src, out, prefix, units=()):
    name = src.stem.upper()
    if not re.fullmatch('[A-Z0-9_]{1,8}',name):
        raise ValueError('Bad project ID')
    meta = descriptor(src, name)
    flags = ['-Os', '-m45', '-msoft-float', '-ffreestanding', '-fno-builtin',
             '-fexec-charset=CP866', '-Wall', '-Wextra', '-I', str(SDK)]
    def run(tool,*args):
        return subprocess.check_output([prefix+tool,*args],cwd=tmp)
    with TemporaryDirectory() as tmp:
        objects=[]
        references=set()
        for i,unit in enumerate((src,*units)):
            obj=f'unit{i}.o'
            run('gcc',*flags,'-x','c','-c',unit,'-o',obj)
            objects.append(obj)
            references.update(word.decode() for word in run('nm','-u',obj).split())
        rights=3
        used=[]
        for row in (SDK/'calls.h').read_text().splitlines():
            match=re.fullmatch(r'NEON_CALL\((\w+),(\d+),\d+,\d+\)', row)
            if match and '_neon_'+match[1] in references:
                op=int(match[2])
                if op>=71: rights|=64
                elif 42<=op<=49 or 61<=op<=66: rights|=32
                elif op!=51 and not 58<=op<=60: rights|=16
                used.append(row)
        # Link only the new register bridges referenced by this application.
        (Path(tmp)/'used_calls.h').write_text('\n'.join(used)+'\n',encoding='ascii')
        run('gcc',*flags,'-I',tmp,'-DNEON_LINK_USED','-c',SDK/'runtime.S','-o','runtime.o')
        lib = run('gcc',*flags,'-print-libgcc-file-name').decode().strip()
        run('ld','-N','-T',SDK/'native.ld','-o','app.out','runtime.o',*objects,lib)
        run('objcopy','-O','binary','app.out','app.bin')
        symbols={f[2]:int(f[0],16) for row in run('nm','app.out').decode().splitlines()
                 if len(f:=row.split())==3}
        raw=(Path(tmp)/'app.bin').read_bytes()
        text=symbols['_text_end']-0xc018
        data=symbols['_data_end']-symbols['_text_end']
        bss=symbols['_image_end']-symbols['_data_end']
        entry=symbols['_app_main']-0xc018
        if len(raw)!=text+data or not 0<=entry<text or 24+len(raw)+bss+512>8192:
            raise ValueError('Program exceeds DNX single bank')
        payload=struct.pack('<4s10H',b'DNEX',1,1,text,data,bss,entry,512,1,rights,0)+raw
    folder=out/name
    folder.mkdir()
    (folder/(name+'.DNX')).write_bytes(payload)
    (folder/'APP.INF').write_bytes(meta)
    print(name, len(payload), 'bytes', bss, 'BSS')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('source',type=Path)
    cli.add_argument('output',type=Path)
    cli.add_argument('--prefix',default=os.environ.get('PDP11_PREFIX','pdp11-aout-'))
    cli.add_argument('--unit',type=Path,action='append',default=[])
    a=cli.parse_args()
    if not which(a.prefix+'gcc'): cli.error('Set PDP11_PREFIX to the absolute path ending in pdp11-aout-')
    compile_gcc(a.source.resolve(),a.output.resolve(),a.prefix,[p.resolve() for p in a.unit])
