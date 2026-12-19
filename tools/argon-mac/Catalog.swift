import Foundation

// NCAT1 is a sequence of fixed records, not a dump of the DNFS on-disk layout.
// Keep partial results private until the terminator, CRC and parent tree agree.
struct CatalogDecoder {
    private struct Node {
        let parent: Int
        let directory: Bool
        let name: String
        let size: Int64
    }
    private static let width = 24
    private static let limit = 4096
    private var partial = [UInt8]()
    private var crc: UInt16 = 0xffff
    private var nodes = [Int: Node]()
    private var finished = false
    var count: Int { nodes.count }

    mutating func feed(_ bytes: ArraySlice<UInt8>) throws -> [Item]? {
        for byte in bytes {
            guard !finished else { throw Problem("Лишние данные после каталога.") }
            partial.append(byte)
            if partial.count == Self.width {
                try record(partial)
                partial.removeAll(keepingCapacity: true)
            }
        }
        return finished ? try tree() : nil
    }

    private mutating func record(_ bytes: [UInt8]) throws {
        func word(_ offset: Int) -> Int { Int(bytes[offset]) | (Int(bytes[offset+1]) << 8) }
        let id = word(0), parent = word(2), kind = word(8)
        if id == 0 {
            guard bytes[4..<10].allSatisfy({$0 == 0}),
                  bytes[10..<15].elementsEqual("NCAT1".utf8),
                  bytes[15...].allSatisfy({$0 == 0}) else {
                throw Problem("Неизвестный формат каталога. Проверьте версию ОС Неона.")
            }
            guard parent == Int(crc) else { throw Problem("Контрольная сумма каталога не совпала. Повторите обмен.") }
            finished = true
            return
        }
        let length = Int64(word(4)) | (Int64(word(6)) << 16)
        guard id <= Self.limit, parent <= Self.limit, nodes[id] == nil,
              kind == 1 || (kind == 2 && length == 0),
              let end = bytes[10...].firstIndex(of: 0), bytes[end...].allSatisfy({$0 == 0}) else {
            throw Problem("Повреждена запись каталога.")
        }
        // NEON uses uppercase CP866 8.3 names, including Ё.
        var name = ""
        for b in bytes[10..<end] {
            switch b {
            case 0x80...0x9f: name.unicodeScalars.append(Unicode.Scalar(0x410 + Int(b) - 0x80)!)
            case 0xf0: name.append("Ё")
            case 0...127: name.unicodeScalars.append(Unicode.Scalar(b))
            default: throw Problem("Недопустимый символ в имени.")
            }
        }
        guard Neon.valid(name) else { throw Problem("Недопустимое имя в каталоге Неона.") }
        nodes[id] = Node(parent:parent, directory:kind == 2, name:name, size:length)
        for byte in bytes {
            crc ^= UInt16(byte) << 8
            for _ in 0..<8 { crc = (crc << 1) ^ (crc & 0x8000 == 0 ? 0 : 0x1021) }
        }
    }

    private func tree() throws -> [Item] {
        var paths = [0:""], unique = Set<String>(), items = [Item]()
        // A move can put a parent after its children in physical scan order.
        // Resolve iteratively, including empty directories, without recursion.
        for key in nodes.keys {
            var cursor = key, chain = [Int](), seen = Set<Int>()
            while paths[cursor] == nil {
                guard seen.insert(cursor).inserted, let node = nodes[cursor],
                      node.parent == 0 || nodes[node.parent]?.directory == true else {
                    throw Problem("В каталоге отсутствует папка или обнаружен цикл.")
                }
                chain.append(cursor)
                cursor = node.parent
            }
            var path = paths[cursor]!
            for index in chain.reversed() {
                let node = nodes[index]!
                path += "/" + node.name
                guard unique.insert(path).inserted else { throw Problem("Повторяющийся путь в каталоге.") }
                paths[index] = path
                items.append(Item(path:path, size:node.size, directory:node.directory))
            }
        }
        return items.sorted { $0.path.localizedStandardCompare($1.path) == .orderedAscending }
    }
}
