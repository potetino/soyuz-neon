import AppKit
import Darwin

enum Smoke {
    static func start(_ app:Delegate) {
        let m=app.model
        let dir=URL(fileURLWithPath:ProcessInfo.processInfo.environment["SMOKE_DIR"]!,isDirectory:true)
        if ProcessInfo.processInfo.environment["ARGON_CATALOG_TEST"] != nil {
            catalogSession(app, dir)
            return
        }
        let probe=dir.appendingPathComponent("Пример очень длинного имени.MOD")
        let data=Data((0..<65537).map{UInt8($0%256)})
        try! data.write(to:probe)
        m.clearHistory()
        m.peer="192.0.2.158";m.preferred=""
        func snap(_ name:String) {
            let view=app.window.contentView!
            view.layoutSubtreeIfNeeded()
            let rect=view.bounds
            let image=view.bitmapImageRepForCachingDisplay(in:rect)!
            view.cacheDisplay(in:rect,to:image)
            try! image.representation(using:.png,properties:[:])!.write(to:dir.appendingPathComponent(name+".png"))
            print(name,m.local,m.command);fflush(stdout)
        }
        func after(_ work:@escaping ()->Void){ DispatchQueue.main.asyncAfter(deadline:.now()+0.55,execute:work) }
        func client(_ get:Bool) {
            let port=m.port
            DispatchQueue.global().async{
                let fd=socket(AF_INET,SOCK_STREAM,0)
                defer { Darwin.close(fd) }
                var sa=sockaddr_in()
                sa.sin_len=16; sa.sin_family=UInt8(AF_INET)
                sa.sin_port=port.bigEndian;sa.sin_addr.s_addr=inet_addr("127.0.0.1")
                let rc=withUnsafePointer(to:&sa){p in
                    p.withMemoryRebound(to:sockaddr.self,capacity:1){connect(fd,$0,16)}
                }
                precondition(rc==0)
                if get {
                    var incoming=Data()
                    var buf=[UInt8](repeating:0,count:4096)
                    while true {
                        let count=recv(fd,&buf,buf.count,0)
                        if count==0 {break}
                        precondition(count>0)
                        incoming.append(contentsOf:buf.prefix(count))
                    }
                    precondition(data==incoming)
                } else {
                    let f=FileHandle(fileDescriptor:fd,closeOnDealloc:false)
                    try! f.write(contentsOf:data)
                    var c:UInt8=0
                    precondition(recv(fd,&c,1,0)==0)
                }
            }
        }
        func check(_ stage:Stage,_ label:String){
            snap(label)
            if m.stage != stage {print("unexpected",m.stage,m.error);exit(2)}
        }
        after {
            check(.idle,"start")
            precondition(!m.catalog.isEmpty)
            m.reset(true)
            after {
                m.pick(m.catalog.first{$0.path.hasSuffix("/ASM94INV.MOD")}!)
                after {
                    check(.idle,"catalog-selection")
                    m.reset(false);m.peer="127.0.0.1";m.folder=dir
                    let provider=NSItemProvider(object:probe as NSURL)
                    m.drop([provider])
                    after {
                        check(.waiting,"command")
                        precondition(m.name=="ПРИМЕР_О.MOD")
                        client(true)
                        after {
                            check(.done,"sent")
                            m.pick(m.result!)
                            m.begin()
                            after {
                                check(.waiting,"return")
                                client(false)
                                after { after {
                                    check(.done,"saved")
                                    let saved=try! Data(contentsOf:URL(fileURLWithPath:m.result!.destination!))
                                    precondition(saved==data && m.hashMatches==true)
                                    m.reset(false)
                                    m.add([probe,probe])
                                    after {
                                        check(.waiting,"queue")
                                        precondition(m.name=="ПРИМЕР_2.MOD")
                                        m.stop()
                                        after {
                                            check(.idle,"cancel")
                                            print("UI verified");fflush(stdout)
                                            NSApp.terminate(nil)
                                        }
                                    }
                                }}
                            }
                        }
                    }
                }
            }
        }
    }

    // Only built into the separate Test.app, with its own preferences.
    private static func catalogSession(_ app:Delegate, _ dir:URL) {
        let m=app.model
        m.clearHistory(); m.peer="127.0.0.1"; m.preferred=""; m.folder=dir
        m.reset(true)
        func snap(_ key:String, sheet:Bool=false) {
            let window:NSWindow=sheet ? app.window.attachedSheet! : app.window!
            let view=window.contentView!
            view.layoutSubtreeIfNeeded()
            let rect=view.bounds
            let image=view.bitmapImageRepForCachingDisplay(in:rect)!
            view.cacheDisplay(in:rect,to:image)
            try! image.representation(using:.png,properties:[:])!.write(to:dir.appendingPathComponent(key+".png"))
        }
        func submit(_ cmd:String,_ number:String) {
            try! cmd.write(to:dir.appendingPathComponent(number),atomically:true,encoding:.utf8)
        }
        func after(_ work:@escaping ()->Void) {DispatchQueue.main.asyncAfter(deadline:.now()+0.65,execute:work)}
        func waitForFile() {
            if m.stage == .failed {print(m.error);exit(3)}
            if m.stage != .done {after(waitForFile);return}
            snap("catalog-return")
            precondition(m.result?.size==139878)
            print("Catalog UI received",m.result!.sha!)
            NSApp.terminate(nil)
        }
        func waitForList() {
            if case .failed(let message)=m.catalogState {print(message);exit(2)}
            guard m.catalogDate != nil else {after(waitForList);return}
            snap("catalog-live",sheet:true)
            try! JSONEncoder().encode(m.live).write(to:dir.appendingPathComponent("ui-catalog.json"))
            let file=m.live.first{$0.path=="/USER/MUSIC/ASM94INV.MOD"}!
            m.catalogFolder="/USER/MUSIC"
            after {
                snap("catalog-music",sheet:true)
                m.pick(file)
                m.sheet=nil
                after { prepareFile(file) }
            }
        }
        func prepareFile(_ file:Item) {
                precondition(m.name==file.path && m.bytes==file.size && m.validation==nil)
                snap("catalog-picked")
                m.begin()
                after {
                    precondition(m.stage == .waiting)
                    submit(m.command,"1")
                    after(waitForFile)
                }
        }
        after {
            snap("catalog-receive")
            m.sheet = .catalog
            m.loadCatalog()
            after {
                guard case .waiting(let command,_)=m.catalogState else {print(m.catalogState);exit(2)}
                snap("catalog-waiting",sheet:true)
                submit(command,"0")
                after(waitForList)
            }
        }
    }
}
