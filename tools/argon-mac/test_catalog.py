"""Feed real Swift decoder fragmented and malformed NCAT1 streams over loopback."""
from binascii import crc_hqx
import json
from pathlib import Path
import socket
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

probe = Path(sys.argv[1]).resolve()


def entry(n, parent, size, kind, name):
    return struct.pack('<HHIH14s', n, parent, size, kind, name.encode('cp866'))


def complete(body):
    return body + entry(0, crc_hqx(body, 0xffff), 0, 0, 'NCAT1')


def check(case, payload, expected=None):
    with TemporaryDirectory() as temp:
        output = Path(temp)/'catalog.json'
        with subprocess.Popen([probe,'catalog',output,'CAT','0'], stdout=subprocess.PIPE, text=True) as p:
            line=p.stdout.readline()
            assert line.startswith('Каталог 127.0.0.1:'), line
            with socket.create_connection(('127.0.0.1',int(line.split(':')[1])),timeout=4) as conn:
                for i in range(0,len(payload),7):
                    try: conn.sendall(payload[i:i+7])
                    except OSError: break
            out=p.communicate(timeout=6)[0]
            if expected is None:
                assert p.returncode != 0 and not output.exists(), case
            else:
                assert p.returncode == 0, out
                records=json.loads(output.read_text())
                assert {i['path']:None if i['directory'] else i['size'] for i in records}==expected,case
            print(case, 'OK', flush=True)


body = entry(1, 3, 0xfffffffe, 1, 'ЁЖ.БИН') + entry(3, 0, 0, 2, 'ДОКИ')
check('parent after child, 32-bit size, CP866', complete(body), {'/ДОКИ/ЁЖ.БИН':0xfffffffe,'/ДОКИ':None})
check('empty catalog', complete(b''), {})
check('truncated',complete(body)[:-1])
check('bad CRC',body+entry(0,0,0,0,'NCAT1'))
check('unknown protocol',body+entry(0,crc_hqx(body,0xffff),0,0,'NCAT2'))
check('missing parent',complete(body[:24]))
check('cycle',complete(entry(1,2,0,2,'A')+entry(2,1,0,2,'B')))
check('duplicate id',complete(body+body))
check('duplicate name',complete(entry(1,0,1,1,'X')+entry(2,0,1,1,'X')))
check('invalid name',complete(entry(1,0,0,1,'../X')))
check('invalid slot',complete(entry(4097,0,1,1,'X')))
check('file as parent',complete(entry(1,0,0,1,'A')+entry(2,1,0,1,'B')))
