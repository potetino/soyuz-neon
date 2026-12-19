#include "image.hpp"

#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <memory>
#include <set>
#include <unistd.h>

namespace {
using namespace neodia;
using W = char16_t;
using Callback = int (*)(const W *, int);
namespace fs = std::filesystem;

// The Free Pascal WCX ABI uses packed records and 16-bit WideChar on macOS.
#pragma pack(push, 1)
struct OpenInfo {
    const W *name;
    int32_t mode, result;
    W *comment;
    int32_t capacity, length, state;
};
struct Header {
    W archive[1024], name[1024];
    uint32_t flags, packed, packedHigh, unpacked, unpackedHigh;
    int32_t host, crc32, timestamp, version, method, attributes;
    void *comment;
    int32_t capacity, length, state;
};
#pragma pack(pop)
static_assert(offsetof(Header, attributes) == 4096 + 40);
static_assert(sizeof(int) == 4);

struct Reader {
    File file;
    Volume volume;
    std::vector<Member> members;
    size_t index = 0;
    Callback callback = nullptr;
    explicit Reader(const std::string &path) :
        file(File::open(path, O_RDONLY)), volume(file), members(volume.members()) {}
};

thread_local Callback pack_callback = nullptr;

template <typename Operation> int guarded(Operation &&operation) noexcept {
    try { return operation(); }
    catch (const Error &e) { return static_cast<int>(e.status); }
    catch (const std::bad_alloc &) { return 11; }
    catch (const fs::filesystem_error &) { return static_cast<int>(Status::write); }
    catch (...) { return static_cast<int>(Status::data); }
}

std::string utf8(const W *s) { return s ? from_utf16(s) : std::string(); }
Progress progress(Callback callback, const std::string &name) {
    if (!callback) return {};
    return [callback, name = to_utf16(name)](uint32_t count) {
        if (!callback(name.c_str(), int(count))) throw Error(Status::abort, "Cancelled");
    };
}

template <typename Operation> void each_name(const W *list, Operation &&operation) {
    while (list && *list) {
        std::u16string name(list);
        operation(from_utf16(name));
        list += name.size() + 1;
    }
}

void check_path_length(const std::vector<std::string> &path) {
    size_t length = 0;
    for (const auto &part : path) length += 1 + part.size();
    if (length > 1024) throw Error(Status::buffer, "Path exceeds WCX header size");
}

} // namespace

#define WCX extern "C" __attribute__((visibility("default")))

WCX int GetPackerCaps() { return 2 | 4 | 8 | 64 | 128; }

WCX int CanYouHandleThisFileW(const W *path) {
    return guarded([&] { return detects_image(utf8(path)) ? 0 : 14; }) == 0;
}
WCX Reader *OpenArchiveW(OpenInfo *o) {
    if (!o) return nullptr;
    Reader *reader = nullptr;
    o->result = guarded([&] {
        reader = new Reader(utf8(o->name));
        return 0;
    });
    return reader;
}
WCX int CloseArchive(Reader *r) { delete r; return 0; }

WCX void SetProcessDataProcW(Reader *r, Callback cb) {
    if (!r || reinterpret_cast<uintptr_t>(r) == UINTPTR_MAX) pack_callback = cb;
    else r->callback = cb;
}

WCX int ReadHeaderExW(Reader *r, Header *header) {
    return guarded([&] {
        if (!r || !header) return 12;
        if (r->index == r->members.size()) return 10;
        const auto &item = r->members[r->index];
        const auto name = to_utf16(item.path);
        if (name.size() >= std::size(header->name)) return 20;
        *header = {};
        std::copy(name.begin(), name.end(), header->name);
        header->packed = header->unpacked = item.entry.size;
        // Double Commander on Unix consumes POSIX st_mode in FileAttr.
        header->host = 3;
        header->attributes = item.entry.kind == Kind::dir ? S_IFDIR | 0755 : S_IFREG | 0644;
        return 0;
    });
}

WCX int ProcessFileW(Reader *r, int action, const W *directory, const W *filename) {
    return guarded([&] {
        if (!r || r->index >= r->members.size()) return 10;
        const auto &item = r->members[r->index++];
        if (action == 0) return 0;
        auto report = progress(r->callback, item.path);
        if (action == 1) { r->volume.extract(item.entry, nullptr, report); return 0; }
        if (action != 2) return 24;
        const fs::path name = filename && *filename ? utf8(filename) : item.path;
        const auto dest = fs::path(utf8(directory)) / name;
        if (dest.empty()) return 16;
        if (item.entry.kind == Kind::dir) {
            fs::create_directories(dest);
        } else {
            if (dest.has_parent_path()) fs::create_directories(dest.parent_path());
            extract_file(r->volume, item.entry, dest.string(), report);
        }
        return 0;
    });
}

WCX int PackFilesW(const W *image, const W *subpath, const W *source,
                   const W *list, int flags) {
    return guarded([&] {
        if (flags & ~2) return 24;
        Transaction tx(utf8(image));
        Volume volume(tx.copy());
        const auto target = archive_parts(utf8(subpath));
        check_path_length(target);
        volume.mkdirs(target);
        const auto source_dir = utf8(source);
        std::set<std::vector<std::string>> seen;
        each_name(list, [&](const std::string &relative) {
            auto host = fs::path(source_dir);
            for (const auto &part : relative_parts(relative)) {
                host /= part;
                if (fs::is_symlink(fs::symlink_status(host)))
                    throw Error(Status::unsupported, "Symbolic link in source path");
            }
            auto dest = target;
            const auto parts = archive_parts(relative);
            dest.insert(dest.end(), parts.begin(), parts.end());
            check_path_length(dest);
            if (!seen.insert(dest).second) throw Error(Status::data, "Duplicate DNFS name in batch");
            if (fs::is_directory(host)) {
                volume.mkdirs(dest);
                if (auto cb = progress(pack_callback, relative)) cb(0);
            } else {
                auto name = dest.back();
                dest.pop_back();
                const int parent = volume.mkdirs(dest);
                auto input = File::open(host.string(), O_RDONLY | O_NOFOLLOW);
                volume.put(parent, name, input, progress(pack_callback, relative));
            }
        });
        tx.commit();
        return 0;
    });
}

WCX int DeleteFilesW(const W *image, const W *list) {
    return guarded([&] {
        Transaction tx(utf8(image));
        Volume volume(tx.copy());
        std::vector<std::pair<int, std::string>> selected;
        each_name(list, [&](std::string path) {
            if (path.size() >= 4 && path.compare(path.size()-3, 3, "*.*") == 0 &&
                (path[path.size()-4] == '/' || path[path.size()-4] == '\\'))
                path.resize(path.size() - 4);
            const auto id = volume.find(archive_parts(path));
            if (id < 1) throw Error(Status::data, "Missing deletion target");
            selected.emplace_back(id, std::move(path));
        });
        for (const auto &[id, path] : selected) {
            if (auto cb = progress(pack_callback, path)) cb(0);
            if (volume.entry(id).live()) volume.remove(id, true);
        }
        tx.commit();
        return 0;
    });
}
