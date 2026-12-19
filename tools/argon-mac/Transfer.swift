import Foundation
import Darwin
import CryptoKit

struct Problem: LocalizedError {
    let text: String
    init(_ text: String) { self.text = text }
    var errorDescription: String? { text }
}

struct Item: Codable, Identifiable {
    var path: String
    var size: Int64
    var id: String { path }
    var name: String { (path as NSString).lastPathComponent }
    var sha: String?
    var destination: String?
    var date: Date?
    var incoming: Bool?
    var directory: Bool?
}

enum Neon {
    static let alphabet = Set("ABCDEFGHIJKLMNOPQRSTUVWXYZАБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ0123456789_")
    static func valid(_ name: String) -> Bool {
        let parts = name.split(separator: ".", omittingEmptySubsequences: false)
        guard (1...2).contains(parts.count) else { return false }
        return parts.enumerated().allSatisfy { n, part in
            !part.isEmpty && part.count <= (n == 0 ? 8 : 3) && part.allSatisfy { alphabet.contains($0) }
        }
    }
    static func pathOK(_ value: String) -> Bool {
        if valid(value) { return true }
        return value.hasPrefix("/") && value.dropFirst().split(separator:"/", omittingEmptySubsequences:false)
            .allSatisfy { valid(String($0)) } && value.count > 1 && !value.hasSuffix("/")
    }
    // Include directories as DNFS files and directories share a namespace.
    static func occupied(_ live:[Item], _ sent:[Item]) -> Set<String> {
        let recent=sent.filter { $0.incoming == false && !$0.path.contains("/") }.map { $0.name.uppercased() }
        let names=live.filter { ($0.path as NSString).deletingLastPathComponent.uppercased() == "/NET/SHARE" }
        return Set(names.map { $0.name.uppercased() } + recent)
    }
    static func needsApproval(_ filename:String) -> Bool {
        let ext=(filename as NSString).pathExtension.precomposedStringWithCanonicalMapping.uppercased()
        return ext.count>3 || ext.contains { !alphabet.contains($0) }
    }
    static func shortName(_ filename: String, avoiding: Set<String> = []) -> String {
        func clean(_ s: String) -> String {
            let letters = s.precomposedStringWithCanonicalMapping.uppercased().map { alphabet.contains($0) ? $0 : "_" }
            return String(letters).split(separator:"_").joined(separator:"_")
        }
        let used=Set(avoiding.map { $0.precomposedStringWithCanonicalMapping.uppercased() })
        let literal=filename.precomposedStringWithCanonicalMapping.uppercased()
        if valid(literal) && !used.contains(literal) { return literal }
        let file = filename as NSString
        let raw = clean(file.deletingPathExtension)
        let stem = raw.isEmpty ? "FILE" : raw
        let suffix = String(clean(file.pathExtension).prefix(3))
        let ext = suffix.isEmpty ? "" : "." + suffix
        var result = String(stem.prefix(8)) + ext
        var i = 2
        while used.contains(result) {
            let tail = "_\(i)"
            guard tail.count<=8 else { return "" }
            result = String(stem.prefix(8-tail.count)) + tail + ext
            i += 1
        }
        return result
    }
    static func command(_ item: Item, _ incoming: Bool, _ address: String, _ port: UInt16) -> String {
        let link = "\(address):\(port)"
        return incoming ? "Отправь файл \(link) \(item.path)" : "Прими файл \(link) \(item.name) \(item.size)"
    }
}

struct LocalIP: Hashable {
    let ip: String
    let device: String
    let mask: UInt32
    static func number(_ ip: String) -> UInt32? {
        var addr = in_addr()
        guard !ip.utf8.contains(0), inet_pton(AF_INET,ip,&addr) == 1 else { return nil }
        return addr.s_addr
    }
    static func lan(_ ip: String) -> Bool {
        guard let n = number(ip)?.bigEndian else { return false }
        return n >> 24 == 10 || n >> 20 == 0xac1 || n >> 16 == 0xc0a8 || n >> 16 == 0xa9fe || ip == "127.0.0.1"
    }
    func matches(_ peer: String) -> Bool {
        guard let a = Self.number(ip), let b = Self.number(peer) else { return false }
        return a & mask == b & mask && (ip != peer || ip == "127.0.0.1")
    }
    static func all() -> [LocalIP] {
        var first: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&first) == 0, let head = first else { return [] }
        defer { freeifaddrs(head) }
        var list: [LocalIP] = []
        var node = first
        while let p = node {
            let dev = p.pointee
            node = dev.ifa_next
            guard dev.ifa_flags & UInt32(IFF_UP) != 0, let addr = dev.ifa_addr,
                  addr.pointee.sa_family == AF_INET, let net = dev.ifa_netmask else { continue }
            var buf = [CChar](repeating:0,count:Int(INET_ADDRSTRLEN))
            guard getnameinfo(addr,socklen_t(addr.pointee.sa_len),&buf,socklen_t(buf.count),nil,0,NI_NUMERICHOST)==0 else {continue}
            let ip = String(cString:buf)
            if lan(ip) {
                let mask = UnsafeRawPointer(net).assumingMemoryBound(to:sockaddr_in.self).pointee.sin_addr.s_addr
                list.append(LocalIP(ip:ip,device:String(cString:dev.ifa_name),mask:mask))
            }
        }
        return list.sorted { $0.device < $1.device }
    }
}

enum Event {
    case catalog([Item])
    case waiting(UInt16,Date), connected, progress(Int64), completed(String,URL?), failure(String)
}

// One worker owns both descriptors. Cancellation never closes a descriptor under poll().
final class Transfer {
    private enum Operation {
        case catalog
        case file(Item, URL?, URL)
    }
    private let operation: Operation
    let local: String, peer: String
    let timeout: TimeInterval
    let emit: (Event)->Void
    let lock = NSLock()
    private var cancelled = false
    func cancel() { lock.lock(); cancelled = true; lock.unlock() }
    private func check() throws {
        lock.lock(); defer { lock.unlock() }
        if cancelled { throw Problem("Обмен отменён.") }
    }
    init(local:String,peer:String,item:Item,file:URL?,folder:URL,timeout:TimeInterval = 300,emit:@escaping (Event)->Void) {
        self.local=local; self.peer=peer; operation = .file(item, file, folder); self.timeout=timeout; self.emit=emit
    }
    init(catalogOn local:String, peer:String, timeout:TimeInterval = 300, emit:@escaping (Event)->Void) {
        self.local=local; self.peer=peer; operation = .catalog; self.timeout=timeout; self.emit=emit
    }
    func run() {
        do {
            switch operation {
            case .catalog: try receiveCatalog()
            case .file(let item, let file, let folder): try exchange(item, file, folder)
            }
        }
        catch { emit(.failure(error.localizedDescription)) }
    }
    private var now:TimeInterval { ProcessInfo.processInfo.systemUptime }
    private func wait(_ fd:Int32, _ flags:Int16, until end:TimeInterval) throws {
        while now < end {
            try check()
            var p = pollfd(fd:fd,events:flags,revents:0)
            let rc = Darwin.poll(&p,1,150)
            if rc > 0 { return }
            if rc < 0 && errno != EINTR { throw Problem("Ошибка сокета. Проверьте сеть.") }
        }
        throw Problem("Время ожидания истекло. Проверьте адрес платы и повторите обмен.")
    }
    private func connectOnce(_ firstPort: UInt16) throws -> Int32 {
        guard let allowed = LocalIP.number(peer), let host = LocalIP.number(local),
              LocalIP.lan(local), LocalIP.lan(peer) else { throw Problem("Укажите локальные IPv4-адреса.") }
        let server = socket(AF_INET,SOCK_STREAM,0)
        guard server >= 0 else { throw Problem("Не удалось открыть сокет.") }
        defer { close(server) }
        var one:Int32 = 1
        setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&one,4)
        var sa = sockaddr_in()
        sa.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        sa.sin_family = sa_family_t(AF_INET)
        sa.sin_addr.s_addr = host
        var port = firstPort
        while true {
            sa.sin_port = port.bigEndian
            let rc = withUnsafePointer(to:&sa) { ptr in
                ptr.withMemoryRebound(to:sockaddr.self,capacity:1){ Darwin.bind(server,$0,socklen_t(MemoryLayout<sockaddr_in>.size)) }
            }
            if rc == 0 { break }
            guard errno == EADDRINUSE && port < 8099 else {
                throw Problem("Не удалось открыть порт на \(local). Проверьте сеть и разрешение macOS на доступ к локальной сети.")
            }
            port += 2
        }
        guard listen(server,4)==0, fcntl(server,F_SETFL,O_NONBLOCK)==0 else { throw Problem("Не удалось начать ожидание.") }
        emit(.waiting(port,Date().addingTimeInterval(timeout)))
        let end = now+timeout
        while true {
            try wait(server,Int16(POLLIN),until:end)
            var remote = sockaddr_in()
            var len = socklen_t(MemoryLayout<sockaddr_in>.size)
            let client = withUnsafeMutablePointer(to:&remote) {ptr in
                ptr.withMemoryRebound(to:sockaddr.self,capacity:1){ accept(server,$0,&len) }
            }
            if client < 0 {
                if errno==EINTR || errno==EAGAIN { continue }
                throw Problem("Не удалось принять подключение.")
            }
            if remote.sin_addr.s_addr != allowed { close(client); continue }
            guard setsockopt(client,SOL_SOCKET,SO_NOSIGPIPE,&one,4)==0, fcntl(client,F_SETFL,O_NONBLOCK)==0
            else { close(client); throw Problem("Ошибка настройки TCP.") }
            emit(.connected)
            return client
        }
    }

    private func receiveCatalog() throws {
        let client = try connectOnce(8003)
        defer { close(client) }
        var decoder = CatalogDecoder()
        var buffer = [UInt8](repeating:0, count:4096)
        var end = now + 60
        while true {
            try wait(client, Int16(POLLIN), until:end)
            let n = recv(client, &buffer, buffer.count, 0)
            if n < 0 && (errno == EINTR || errno == EAGAIN) { continue }
            guard n > 0 else { throw Problem("Каталог получен не полностью. Повторите запрос.") }
            if let entries = try decoder.feed(buffer.prefix(n)) {
                try check()
                // The guest waits for our FIN after sending the NCAT1 trailer.
                shutdown(client, SHUT_WR)
                emit(.catalog(entries))
                return
            }
            emit(.progress(Int64(decoder.count)))
            end = now + 60
        }
    }
    private func exchange(_ item:Item, _ file:URL?, _ folder:URL) throws {
        let fm = FileManager.default
        let incoming = file == nil
        guard item.size >= 0 && item.size <= Int64(UInt32.max) && Neon.pathOK(item.path) else {
            throw Problem("Неверное имя или размер файла для Неона.")
        }
        let dir = incoming ? folder : fm.temporaryDirectory
        try fm.createDirectory(at:dir,withIntermediateDirectories:true)
        let temp = dir.appendingPathComponent(".argon-\(UUID().uuidString).part")
        defer { try? fm.removeItem(at:temp) }
        let fd:Int32
        if let url=file {
            guard try url.resourceValues(forKeys:[.isRegularFileKey,.isSymbolicLinkKey]).isRegularFile==true,
                  try url.resourceValues(forKeys:[.isSymbolicLinkKey]).isSymbolicLink != true else { throw Problem("Выберите обычный файл.") }
            // Keep the data and advertised length stable while the operator types.
            guard copyfile(url.path,temp.path,nil,copyfile_flags_t(COPYFILE_DATA|COPYFILE_EXCL|COPYFILE_NOFOLLOW)) == 0
            else { throw Problem("Не удалось подготовить копию. Проверьте доступ к файлу и место на Mac.") }
            fd = open(temp.path,O_RDONLY|O_NOFOLLOW)
        } else {
            fd = open(temp.path,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0o600)
        }
        guard fd >= 0 else { throw Problem("Папка недоступна. Выберите другую в настройках.") }
        let handle = FileHandle(fileDescriptor:fd,closeOnDealloc:true)
        defer { try? handle.close() }
        if !incoming {
            guard try handle.seekToEnd() == UInt64(item.size) else { throw Problem("Размер файла изменился. Перетащите его ещё раз.") }
            try handle.seek(toOffset:0)
            unlink(temp.path)
        }
        try check()
        let client = try connectOnce(incoming ? 8001 : 8000)
        defer { close(client) }
        var hash = SHA256(), done:Int64 = 0
        var buffer = [UInt8](repeating:0,count:32768)
        var lastProgress:TimeInterval = 0
        var end = now+60
        while done < item.size {
            try wait(client,Int16(incoming ? POLLIN : POLLOUT),until:end)
            let length = min(Int(item.size-done),buffer.count)
            if incoming {
                let n=recv(client,&buffer,length,0)
                if n<0 && (errno==EINTR || errno==EAGAIN) { continue }
                guard n>0 && n<=length else { throw Problem("Обрыв связи. Получено \(done) из \(item.size) байт. Проверьте размер.") }
                let chunk=Data(buffer.prefix(n))
                try handle.write(contentsOf:chunk)
                hash.update(data:chunk)
                done += Int64(n)
            } else {
                guard let data=try handle.read(upToCount:length),!data.isEmpty else { throw Problem("Ошибка чтения файла.") }
                var offset=0
                while offset<data.count {
                    try wait(client,Int16(POLLOUT),until:end)
                    let n = data.withUnsafeBytes { ptr in Darwin.send(client,ptr.baseAddress!.advanced(by:offset),data.count-offset,0) }
                    if n<0 && (errno==EINTR || errno==EAGAIN) {continue}
                    guard n>0 else { throw Problem("Неон прервал соединение.") }
                    offset += n; end = now+60
                }
                hash.update(data:data)
                done += Int64(data.count)
            }
            if now-lastProgress>0.1 || done==item.size { emit(.progress(done)); lastProgress=now }
            end=now+60
        }
        let digest=hash.finalize().map { String(format:"%02x",$0) }.joined()
        try check()
        if incoming {
            // The Neon sender waits for our FIN. A short grace period catches
            // extra data without relying on inactivity to infer the file size.
            var p=pollfd(fd:client,events:Int16(POLLIN),revents:0)
            if poll(&p,1,700)>0 {
                let extra=recv(client,&buffer,1,0)
                guard extra == 0 else { throw Problem("Пришло больше данных или соединение прервано. Сверьте размер в байтах.") }
            }
            try handle.synchronize()
            try handle.close()
            try check()
            let base=(item.name as NSString).deletingPathExtension
            let ext=(item.name as NSString).pathExtension
            for index in 1...9999 {
                let name=base+(index==1 ? "" : " \(index)")+(ext.isEmpty ? "" : "."+ext)
                let url=dir.appendingPathComponent(name)
                if renamex_np(temp.path,url.path,UInt32(RENAME_EXCL))==0 {
                    shutdown(client,SHUT_WR)
                    emit(.completed(digest,url))
                    return
                }
                if errno != EEXIST { break }
            }
            throw Problem("Не удалось сохранить файл. Проверьте папку приёма.")
        } else {
            guard shutdown(client,SHUT_WR)==0 else { throw Problem("Связь прервалась.") }
            try wait(client,Int16(POLLIN),until:now+300)
            guard recv(client,&buffer,1,0)==0 else { throw Problem("Передача прервана. Проверьте сообщение на Неоне.") }
            emit(.completed(digest,nil))
        }
    }
}
