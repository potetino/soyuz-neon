import Foundation

@main struct Probe {
    static func main() {
        let a=CommandLine.arguments
        guard a.count >= 5 else { exit(64) }
        let live = a[1].hasSuffix("-lan")
        let mode = live ? String(a[1].dropLast(4)) : a[1]
        let listing = mode=="catalog"
        guard ["catalog","send","receive"].contains(mode),
              live ? a.count == (listing ? 5 : 7) : (5...6).contains(a.count),
              let size = Int64(listing ? "0" : a[4]), size >= 0 else { exit(64) }
        let local = live ? a[a.count-2] : "127.0.0.1"
        let peer = live || a.count==6 ? a[a.count-1] : "127.0.0.1"
        let incoming=mode=="receive"
        let path=URL(fileURLWithPath:a[2])
        let item=Item(path:listing ? "CAT" : a[3],size:size)
        var ok=false
        let handler: (Event)->Void = { event in
            switch event {
            case .waiting(let port,_):
                print(listing ? "Каталог \(local):\(port)" : Neon.command(item,incoming,local,port))
                fflush(stdout)
            case .catalog(let entries):
                do {
                    try JSONEncoder().encode(entries).write(to:path, options:.withoutOverwriting)
                    print("OK", entries.count);ok=true
                } catch { print(error) }
            case .completed(let sha,let destination):
                print("OK",sha,destination?.path ?? "");ok=true
            case .failure(let why): print(why)
            default: break
            }
        }
        let job = listing ? Transfer(catalogOn:local,peer:peer,timeout:live ? 300 : 45,emit:handler) :
            Transfer(local:local,peer:peer,item:item,file:incoming ? nil : path,folder:path,
                     timeout:live ? 300 : (a.count>5 ? 1 : 60),emit:handler)
        job.run()
        exit(ok ? 0 : 1)
    }
}
