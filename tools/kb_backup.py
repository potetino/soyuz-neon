"""Перенос знаний и словарей между копиями CF К2—К4. Только обычные файлы."""
import argparse
from base64 import b64decode, b64encode
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import struct
from tempfile import NamedTemporaryFile

import dnfs2
from update_image import check_crc, digest, knowledge, read_image

ROOT='AI/KNOW/'
MASK=re.compile(r'SYSTEM/CONFIG/STATE[45]\.BIN|AI/KNOW/(?:BOOK[AB]\.KIX|P[0-4][0-9]{2}[AB]\.KDB)|AI/DICT/(?:BASE|EXTRA)\.DIC')


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def validate(files):
    """Validate both live indexes. An unreferenced interrupted draft is never activated."""
    require(all(MASK.fullmatch(path) and isinstance(blob,bytes) for path,blob in files.items()),
            'Посторонние записи в копии')
    generations=[]
    state=knowledge(files)
    for layer,limit in [('BASE',367),('EXTRA',499)]:
        data=files.get('AI/DICT/'+layer+'.DIC',b'')
        count,tail=divmod(len(data),512)
        require(not tail and count<=limit and (count or 'AI/DICT/'+layer+'.DIC' not in files),'Длина '+layer)
        for i in range(count):
            block=data[512*i:512*i+512]
            check_crc(block,layer)
            require(struct.unpack_from('<4sHH',block)==(b'NDW1',i,count),'Индекс '+layer)
            end=10
            for _ in range(int.from_bytes(block[8:10],'little')):
                require(end<=506 and 2<=block[end]<=24 and 1<=block[end+1]<=8,'Словарная запись')
                end+=2+block[end]
                require(end<=510,'Граница словарной страницы')
    # Also verify interrupted drafts. A file with a matching name alone is
    # never sufficient reason to replace it during a restore.
    for name,body in files.items():
        if not name.endswith('.KDB'):
            continue
        require(len(body)==512,name)
        check_crc(body,name)
        magic,version,slot,token=struct.unpack_from('<4H',body)
        require((magic,version)==(0x504b,1) and 1<=token<=126 and
                name==ROOT+f'P{slot:03d}{"AB"[token&1]}.KDB' and body[12:14]==b'\x02\0',name)
    for side in 'AB':
        name=ROOT+'BOOK'+side+'.KIX'
        if name not in files:
            continue
        header=files[name]
        require(len(header)==512,name)
        check_crc(header,name)
        magic,version,gen,changed,used=struct.unpack_from('<5H',header)
        require((magic,version)==(0x494b,1) and changed<500 and
                used==1+sum(bool(t) for t in header[11:510]) and used+count<=500,name)
        generations.append(dict(index=side,generation=gen,pages=used))
        for slot,tag in enumerate(header[10:510]):
            if not tag:
                continue
            page=ROOT+f'P{slot:03d}{"AB"[tag&1]}.KDB'
            body=files.get(page,b'')
            require(len(body)==512 and tag&127 and
                    struct.unpack_from('<4H',body)==(0x504b,1,slot,tag&127) and body[12:14]==b'\x02\0',page)
            check_crc(body,page)
    require(generations or not any(k.endswith('.KDB') for k in files),'Нет индекса базы знаний')
    return dict(state=state,roots=generations,files=len(files))


def read_copy(path):
    require(path.is_file() and path.stat().st_size<2_000_000,'Неверный размер копии')
    obj=json.loads(path.read_text('utf8'))
    require(obj['format']=='NEON-KB-1','Версия копии')
    files={k:b64decode(v['bytes'],validate=True) for k,v in obj['files'].items()}
    require(all(sha256(blob).hexdigest()==obj['files'][k]['sha256'] for k,blob in files.items()),
            'Неверная контрольная сумма файла')
    require(manifest(files)==obj['manifest'],'Контрольная сумма состава копии')
    validate(files)
    return files


def manifest(files):
    return sha256(b''.join(k.encode('ascii')+b'\0'+sha256(v).digest()
                           for k,v in sorted(files.items()))).hexdigest()


def store(source,out):
    files={k:v for k,v in read_image(source)[2].items() if MASK.fullmatch(k)}
    report=validate(files)
    obj=dict(format='NEON-KB-1',manifest=manifest(files),
             files={k:dict(bytes=b64encode(v).decode(),sha256=sha256(v).hexdigest()) for k,v in files.items()})
    with NamedTemporaryFile(dir=out.parent) as f:
        f.write(json.dumps(obj,sort_keys=True).encode()); f.flush(); os.fsync(f.fileno())
        require(read_copy(Path(f.name))==files,'Повторная проверка копии')
        os.link(f.name,out)
    return report


def restore(backup,source,out):
    files=read_copy(backup)
    before=digest(source)
    prefix,g,tree=read_image(source)
    require(struct.unpack_from('<H',prefix,736*512+6)[0]>=48,'Нужен образ К2—К4')
    # Never remove a user file which merely resembles a database file.
    old={k:v for k,v in tree.items() if MASK.fullmatch(k)}
    validate(old)
    for k in old:
        del tree[k]
    tree.update(files)
    with NamedTemporaryFile(dir=out.parent) as f:
        f.write(prefix)
        dnfs2.initialize(f,g['sectors'],list(dnfs2.tree_entries(tree)),serial=g['serial']%65535+1,slots=g['slots'])
        f.flush(); os.fsync(f.fileno())
        actual,_,loaded=read_image(Path(f.name))
        require(loaded==tree and actual==prefix and digest(source)==before,'Образ изменился при проверке')
        os.link(f.name,out)
    return validate(files)


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    commands=cli.add_subparsers(dest='op',required=True)
    for name,params in [('save',['image','copy']),('check',['copy']),('restore',['copy','image','output'])]:
        p=commands.add_parser(name)
        for arg in params:
            p.add_argument(arg,type=Path)
    a=cli.parse_args()
    info=store(a.image,a.copy) if a.op=='save' else validate(read_copy(a.copy)) if a.op=='check' else restore(a.copy,a.image,a.output)
    print(json.dumps(info,ensure_ascii=False,indent=2))
