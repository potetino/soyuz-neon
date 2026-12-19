import Foundation
@main struct NamesTest {
    static func main() {
        let occupied=Neon.occupied([Item(path:"/NET/SHARE/ОТЧЁТ_ЗА.TXT",size:1),
                                    Item(path:"/USER/ОТЧЁТ__2.TXT",size:1),
                                    Item(path:"/NET/SHARE/ПАПКА",size:0,directory:true)],
                                   [Item(path:"ПРОБА.TXT",size:3,incoming:false)])
        precondition(occupied==["ОТЧЁТ_ЗА.TXT","ПАПКА","ПРОБА.TXT"])
        precondition(Neon.shortName("отчёт за год.txt",avoiding:occupied)=="ОТЧЁТ__2.TXT")
        precondition(Neon.shortName("ёжик_2.бИн")=="ЁЖИК_2.БИН")
        precondition(Neon.shortName("проба.txt",avoiding:occupied)=="ПРОБА_2.TXT")
        precondition(Neon.needsApproval("снимок.jpeg") && !Neon.needsApproval("снимок.bmp"))
        var names=Set<String>()
        for _ in 0..<128 {
            let name=Neon.shortName("длинный файл.txt",avoiding:names)
            precondition(Neon.valid(name) && names.insert(name).inserted)
        }
        print("Swift K4 OK. CP866, direct children, extensions, 128 collisions")
    }
}
