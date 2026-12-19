import sys,subprocess,socket,hashlib,os,tempfile,json
from pathlib import Path
from verify import LEGACY,Verify,ROOT,digest
from verify_layout import ask,LayoutNeon,close,dnfs2
b=ROOT/'build/argon-mac'
app=b/'probe'
def begin(direction,path,name,size,*opts):
    p=subprocess.Popen([app,direction,path,name,str(size),*opts],stdout=subprocess.PIPE,text=True)
    cmd=p.stdout.readline().strip()
    print(cmd,flush=True)
    assert 'файл 127.0.0.1:' in cmd,cmd
    return p,cmd,int(cmd.split()[2].split(':')[1])
def finish(p,data):
    out=p.communicate(timeout=8)[0]
    assert p.returncode==0 and hashlib.sha256(data).hexdigest() in out, out

def errors(d):
    for size,body in [(10,b'X'),(1,b'oversize'),(0,b'bad')]:
        p,_,port=begin('receive',d,'BAD.BIN',size)
        with socket.create_connection(('127.0.0.1',port)) as c:c.sendall(body)
        assert p.wait(5)!=0 and not list(d.iterdir())
    p,_,port=begin('receive',d,'NO.BIN',3,'192.0.2.158')
    with socket.create_connection(('127.0.0.1',port)) as c:c.sendall(b'bad')
    assert p.wait(5)!=0 and not list(d.iterdir())
    with socket.socket() as s:
        s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1);s.bind(("127.0.0.1",8001));s.listen()
        p,_,port=begin('receive',d,'EMPTY',0)
        assert port!=8001
        with socket.create_connection(('127.0.0.1',port)) as c: assert c.recv(1)==b''
        finish(p,b'')
    print("Rejection / empty / port collision OK",flush=True)

def run(rel):
    with tempfile.TemporaryDirectory(dir=b) as tmp:
        folder=Path(tmp)
        d=folder/'receive';d.mkdir()
        errors(d)
        v=Verify(ROOT/'release'/rel,folder/'run')
        w,hd,fd=v.images('guest')
        with LayoutNeon(w,hd,fd,extra=('-argon',),harness=ROOT/'build/network12/model/neonh',rom=LEGACY) as n:
            v.boot(n)
            ask(v,n,'Запусти Аргон','АРГОН найдена.')
            for name,data in [('ТЕСТ.БИН',bytes(range(256))*2+b'!'),('DEMO.MOD',(v.build/'NEON32.MOD').read_bytes())]:
                src=folder/'тестовый файл.mod'
                src.write_bytes(data)
                p,cmd,_=begin('send',src,name,len(data))
                ask(v,n,cmd,'Файл принят в NET/SHARE',12000)
                finish(p,data)
                (d/name).write_bytes(b'original')
                p,cmd,_=begin('receive',d,name,len(data))
                ask(v,n,cmd,'Файл отправлен.',12000)
                finish(p,data)
                assert (d/name).read_bytes()==b'original'
                assert (d/name.replace('.',' 2.')).read_bytes()==data
            close(v,n)
            assert not n.word(v.sym['_fault_pc'])
        files=dnfs2.contents(hd)[1]
        assert files['NET/SHARE/DEMO.MOD']==data
        assert files['NET/SHARE/ТЕСТ.БИН']==bytes(range(256))*2+b'!'
        print('Passed',rel,flush=True)
        (b/(rel+'.json')).write_text(json.dumps(dict(image=digest(v.build/'NEODIA.img'),harness=digest(ROOT/'build/network12/model/neonh'),sha256=digest(src),commands=list(v.cases)),indent=2,ensure_ascii=False))

if __name__=='__main__':
    for rel in sys.argv[1:]:run(rel)
