"""Add trusted Neon C packages or source code to a new regular CF file."""
from pathlib import Path
from shutil import copyfileobj
from tempfile import TemporaryDirectory
import argparse
import os
import re
import struct
import sys

sdk = Path(__file__).resolve().parent
sys.path.insert(0, str(sdk/'lib' if (sdk/'lib').is_dir() else sdk.parent/'tools'))
import dnfs2


def package(folder):
    name = folder.name
    if not re.fullmatch(r'[A-Z0-9_]{1,8}', name):
        raise ValueError('Invalid directory ID')
    expected = {'APP.INF', name+'.DNX'}
    if not folder.is_dir() or folder.is_symlink():
        raise ValueError('Select a package directory')
    paths = [p for p in folder.iterdir() if p.name!='.DS_Store']
    if {p.name for p in paths} != expected or any(
            p.is_symlink() or not p.is_file() or p.stat().st_size>8192 for p in paths):
        raise ValueError('Expected APP.INF and ID.DNX')
    meta = (folder/'APP.INF').read_bytes()
    fields = meta.decode('cp866').split('\n')
    if len(fields)!=11 or fields[-1] or len(meta)>512 or fields[:2]!=['APP1',name] or fields[4]!=name+'.DNX':
        raise ValueError('Descriptor and folder ID do not match')
    for s,width in zip(fields, (4,8,36,36,20,54,64,34,12,8)):
        if not 1<=len(s)<=width or any(ord(c)<32 or ord(c)==127 for c in s):
            raise ValueError('Invalid descriptor field')
    if fields[9]==name or not re.fullmatch(r'-|[A-Z0-9_]{1,8}',fields[9]):
        raise ValueError('Invalid dependency')
    body=(folder/fields[4]).read_bytes()
    if len(body)<24: raise ValueError('Short DNX')
    magic,version,abi,text,data,bss,entry,stack,banks,rights,other=struct.unpack_from('<4s10H',body)
    if ((magic,version,abi,banks,other)!=(b'DNEX',1,1,1,0) or rights&~0x73 or
        entry>=text or (entry|text|stack)&1 or not 64<=stack<=2048 or
        24+text+data!=len(body) or len(body)+bss+stack>8192):
        raise ValueError('Incompatible DNX header')
    root='DOWNLOAD/'+name
    return {root:None,root+'/APP.INF':meta,root+'/'+fields[4]:body}


def stage(source,target,packages,sources):
    if not source.is_file() or os.path.lexists(target):
        raise ValueError('Choose an existing IMG file and a new output name')
    if not (packages or sources):
        raise ValueError('Specify a package or --source FILE.C')
    info,old=dnfs2.contents(source)
    if info['recovered_superblocks'] or info['recovered_slots']:
        raise ValueError('Repair the file system first')
    extra={}
    for folder in packages:
        additions=package(folder)
        if set(additions)&(set(old)|set(extra)):
            raise ValueError('Package already staged: '+folder.name)
        extra.update(additions)
    for src in sources:
        if not re.fullmatch(r'[A-Z0-9_]{1,8}\.[CH]',src.name.upper()):
            raise ValueError('Use an 8.3 project name')
        key='USER/SRC/'+src.name.upper()
        data=src.read_text(encoding='utf-8-sig').encode('cp866')
        if len(data)>(2048 if key.endswith(".H") else 4096) or any(len(line)>96 for line in data.splitlines()) or b'\0' in data:
            raise ValueError('Source too large or contains NUL')
        if key in old or key in extra: raise ValueError('Source already exists: '+key)
        extra[key]=data
    for parent in ('DOWNLOAD','USER','USER/SRC'):
        if parent in old and old[parent] is not None:
            raise ValueError('Not a directory: '+parent)
    paths={'DOWNLOAD':None,'USER':None,'USER/SRC':None,**extra}
    with TemporaryDirectory(dir=target.parent) as tmp:
        candidate=Path(tmp)/'candidate.img'
        with source.open('rb') as src, candidate.open('x+b') as dst:
            copyfileobj(src,dst,1024*1024)
            dnfs2.add_entries(dst,info,paths)
            dst.flush()
            os.fsync(dst.fileno())
        if dnfs2.contents(candidate)[1]!={**old,**paths}:
            raise ValueError('Verification failed')
        # Atomic no-replace publication. On Windows os.rename rejects existing paths.
        if os.name=='nt': os.rename(candidate,target)
        else: os.link(candidate,target)
    print('Verified:',target)


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('input',type=Path)
    cli.add_argument('output',type=Path)
    cli.add_argument('packages',type=Path,nargs='*')
    cli.add_argument('--source',type=Path,action='append',default=[])
    args=cli.parse_args()
    try: stage(args.input,args.output,args.packages,args.source)
    except (OSError, ValueError) as exc: cli.error(str(exc))
