"""Refresh catalogued estimates from a tested CF image. Never run on the guest."""
from hashlib import sha256
import json, subprocess, sys
from tempfile import TemporaryDirectory
from pathlib import Path
import dnfs2

def scan(image, probe):
    result={}
    with TemporaryDirectory() as d:
        for name,body in dnfs2.contents(image)[1].items():
            if not name.startswith('USER/MUSIC/') or not body:
                continue
            item=Path(d)/Path(name).name
            item.write_bytes(body)
            ms=int(subprocess.check_output([probe,item]))
            result[sha256(body).hexdigest()]=ms
    return result

if __name__ == '__main__':
    print(json.dumps(scan(Path(sys.argv[1]), Path(sys.argv[2]).resolve()), indent=2,sort_keys=True))
