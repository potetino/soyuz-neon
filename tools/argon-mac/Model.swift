import AppKit
import SwiftUI

enum Stage: Equatable { case idle, preparing, waiting, connected, done, failed }
enum Sheet: Int, Identifiable { case settings, catalog, recent, help; var id:Int {rawValue} }
enum CatalogState {
    case idle, preparing, waiting(String,Date), receiving(Int64), failed(String)
    var active:Bool {
        switch self {
        case .preparing, .waiting, .receiving: return true
        default: return false
        }
    }
}

final class Model: ObservableObject {
    @Published var incoming=false
    @Published var stage:Stage = .idle
    @Published var sheet:Sheet?
    @Published var source:URL?
    @Published var name=""
    @Published var size=""
    @Published var progress:Int64=0
    @Published var deadline=Date()
    @Published var error=""
    @Published var result:Item?
    @Published var port:UInt16=0
    @Published var editingName=false
    @Published var pendingName=""
    @Published var queue:[URL]=[]
    @Published var confirmSuffix=false
    private var batchNames=Set<String>()
    var used:Set<String> { Neon.occupied(live,history).union(batchNames) }
    @Published var history:[Item]=[]
    @Published var peer:String
    @Published var folder:URL
    @Published var preferred:String
    @Published var networks:[LocalIP]=[]
    @Published var activeIP=""
    @Published var catalogState:CatalogState = .idle
    @Published var live:[Item]=[]
    @Published var catalogDate:Date?
    @Published var catalogFolder=""
    @Published var catalogStale=false
    private var ticket=UUID()
    private var worker:Transfer?
    private let jobs=DispatchQueue(label:"neon.file.transfer",qos:.userInitiated)
    let catalog:[Item]
    let defaults:UserDefaults

    init(defaults:UserDefaults = .standard) {
        self.defaults=defaults
        peer=defaults.string(forKey:"peer") ?? ""
        preferred=defaults.string(forKey:"interface") ?? ""
        let downloads=FileManager.default.urls(for:.downloadsDirectory,in:.userDomainMask).first!
        folder=defaults.string(forKey:"folder").map { URL(fileURLWithPath:$0) } ?? downloads.appendingPathComponent("Союз-Неон")
        let data=Bundle.main.url(forResource:"Catalog",withExtension:"json").flatMap{try? Data(contentsOf:$0)}
        catalog=(try? JSONDecoder().decode([Item].self,from:data ?? Data())) ?? []
        history=(try? JSONDecoder().decode([Item].self,from:defaults.data(forKey:"recent") ?? Data())) ?? []
        refresh()
    }
    func refresh() { networks=LocalIP.all() }
    var local:String {
        if !preferred.isEmpty { return networks.contains(where:{$0.ip==preferred}) ? preferred : "" }
        return networks.first(where:{$0.matches(peer)})?.ip ?? ""
    }
    var busy:Bool { catalogState.active || stage == .preparing || stage == .waiting || stage == .connected }
    var bytes:Int64 { Int64(size.filter{!$0.isWhitespace}) ?? -1 }
    var path:String {
        var value=name.trimmingCharacters(in:.whitespacesAndNewlines).precomposedStringWithCanonicalMapping.uppercased()
        if value.contains("/") && !value.hasPrefix("/") { value="/"+value }
        return value
    }
    var item:Item { Item(path:path,size:bytes) }
    var command:String { Neon.command(item,incoming,activeIP,port) }
    var validation:String? {
        if !incoming && (!Neon.valid(path) || used.contains(path)) {return "Задайте свободное имя 8.3 для /NET/SHARE."}
        if !Neon.pathOK(path) { return "Имя в формате 8.3 или полный путь, например /USER/DOCS/README.TXT" }
        if !(0...Int64(UInt32.max)).contains(bytes) { return "Введите точный размер файла в байтах." }
        if Neon.command(item,incoming,local.isEmpty ? "255.255.255.255" : local,8000).count > 96 { return "Слишком длинная команда. Переместите файл на Неоне в /NET/SHARE." }
        return nil
    }
    var hashMatches:Bool? {
        guard let f=result, let current=f.sha, f.incoming == true else {return nil}
        let key=f.path.hasPrefix("/NET/SHARE/") ? f.name : f.path
        guard let ref=history.first(where:{$0.incoming == false && $0.path == key})?.sha else {return nil}
        return current == ref
    }
    var recent:[Item] {
        var seen=Set<String>()
        return history.filter{seen.insert($0.path).inserted}
    }
    func saveNetwork(_ ip:String,_ selected:String,_ dir:URL) {
        if ip != peer {
            live=[]; catalogFolder=""; catalogDate=nil; catalogStale=false; catalogState = .idle
        }
        peer=ip;preferred=selected;folder=dir
        defaults.set(ip,forKey:"peer");defaults.set(selected,forKey:"interface");defaults.set(dir.path,forKey:"folder")
        refresh()
    }
    func clearHistory() {
        defaults.removeObject(forKey:"recent")
        history=[]
    }
    func loadCatalog() {
        guard !busy && queue.isEmpty else {return}
        refresh()
        let address=local
        guard !address.isEmpty else {
            catalogState = .failed("Нет сети для адреса платы \(peer). Проверьте настройки подключения.")
            return
        }
        let id=UUID()
        ticket=id
        catalogState = .preparing
        let job=Transfer(catalogOn:address,peer:peer) { [weak self] event in
            DispatchQueue.main.async { [weak self] in
                guard let self=self, self.ticket==id else {return}
                switch event {
                case .waiting(let port, let end):
                    self.catalogState = .waiting("Каталог \(address):\(port)",end)
                case .connected: self.catalogState = .receiving(0)
                case .progress(let count): self.catalogState = .receiving(count)
                case .catalog(let entries):
                    if !entries.contains(where:{$0.directory == true && $0.path == self.catalogFolder}) {
                        self.catalogFolder=""
                    }
                    self.live=entries
                    self.catalogDate=Date()
                    self.catalogStale=false
                    self.catalogState = .idle
                    self.worker=nil
                case .failure(let message):
                    self.catalogState = .failed(message)
                    self.worker=nil
                case .completed: break
                }
            }
        }
        worker=job
        jobs.async {job.run()}
    }
    func cancelCatalog() {
        guard catalogState.active else {return}
        ticket=UUID()
        worker?.cancel()
        worker=nil
        catalogState = .idle
    }
    func reset(_ receive:Bool) {
        cancelCatalog()
        ticket=UUID(); worker?.cancel(); worker=nil
        stage = .idle
        progress=0; port=0; error=""; result=nil; activeIP=""
        confirmSuffix=false
        incoming=receive; source=nil; name="";size=""; queue=[]
    }
    func pick(_ entry:Item) {
        reset(true)
        name=entry.path; size=String(entry.size)
    }
    func chooseFile() {
        let panel=NSOpenPanel()
        panel.title="Отправить на Неон"; panel.prompt="Подготовить"
        panel.allowsMultipleSelection=true;panel.canChooseDirectories=false
        if panel.runModal() == .OK { add(panel.urls) }
    }
    func add(_ files:[URL]) {
        guard !files.isEmpty else {return}
        if sheet == .catalog || sheet == .recent {NSSound.beep();return}
        if stage == .failed { reset(false) }
        if busy || !queue.isEmpty {
            queue.append(contentsOf:files)
            return
        }
        reset(false)
        batchNames.removeAll()
        queue=files
        next()
    }
    func next() {
        guard !queue.isEmpty else { return }
        let urls=queue
        reset(false)
        queue=Array(urls.dropFirst())
        let url=urls[0]
        source=url
        name=Neon.shortName(url.lastPathComponent,avoiding:used)
        confirmSuffix=Neon.needsApproval(url.lastPathComponent)
        if confirmSuffix { rename(); return }
        begin()
    }
    func begin() {
        guard !busy else {return}
        refresh(); error="";progress=0;port=0;result=nil
        if let url=source {
            guard let meta=try? url.resourceValues(forKeys:[.fileSizeKey,.isRegularFileKey,.isSymbolicLinkKey]),meta.isRegularFile==true,meta.isSymbolicLink != true,
                  let count=meta.fileSize else { fail("Выберите обычный файл. Папку можно предварительно сжать в Finder.");return }
            size=String(count)
        }
        if !incoming && confirmSuffix { rename(); return }
        if !incoming && source==nil {reset(false);return}
        if let why=validation {fail(why);return}
        activeIP=local
        if activeIP.isEmpty {
            fail("Нет подходящего подключения к \(peer). Проверьте IP платы и выберите адрес Mac в настройках.");return
        }
        stage = .preparing
        let id=UUID();ticket=id
        let job=Transfer(local:activeIP,peer:peer,item:item,file:source,folder:folder){ [weak self] e in
            DispatchQueue.main.async { [weak self] in
                guard let self=self,self.ticket==id else { return }
                switch e {
                case .waiting(let port,let date):
                    self.port=port;self.deadline=date;self.stage = .waiting
                case .connected:self.stage = .connected
                case .progress(let count):self.progress=count
                case .failure(let text):self.fail(text)
                case .catalog: break
                case .completed(let sha,let url):
                    if !self.incoming { self.batchNames.insert(self.path) }
                    if !self.incoming && self.catalogDate != nil { self.catalogStale=true }
                    var file=self.item
                    file.sha=sha; file.destination=url?.path;file.date=Date();file.incoming=self.incoming
                    self.history=Array(([file]+self.history).prefix(30))
                    self.defaults.set(try? JSONEncoder().encode(self.history),forKey:"recent")
                    self.result=file;self.stage = .done;self.worker=nil
                    if !self.queue.isEmpty {
                        DispatchQueue.main.asyncAfter(deadline:.now()+2) { [weak self] in
                            guard self?.ticket==id else {return}
                            self?.next()
                        }
                    }
                }
            }
        }
        worker=job
        jobs.async { job.run() }
    }
    func fail(_ text:String) { error=text; stage = .failed; worker=nil }
    func stop() {
        cancelCatalog()
        worker?.cancel()
        ticket=UUID()
        worker=nil; stage = .idle; error="";queue=[]
        if !incoming {source=nil;name="";size=""}
    }
    func rename() {
        pendingName=used.contains(name) ? Neon.shortName(name,avoiding:used) : name
        worker?.cancel(); ticket=UUID(); worker=nil
        editingName=true
    }
    func reveal(_ path:String) { NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath:path)]) }
    func copy(_ text:String) {
        let b=NSPasteboard.general;b.clearContents();b.setString(text,forType:.string)
    }
}
