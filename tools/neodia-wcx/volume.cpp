#include "image.hpp"

#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <set>
#include <utility>

namespace neodia {
namespace {

using Sector = std::array<uint8_t, 512>;
using Range = std::pair<uint32_t, uint32_t>;

[[noreturn]] void damaged() { throw Error(Status::damaged, "Invalid DNFS metadata"); }
uint16_t word(const Sector &s, size_t i) { return uint16_t(s[i] | s[i + 1] << 8); }
uint32_t dword(const Sector &s, size_t i) { return word(s, i) | (uint32_t(word(s, i+2)) << 16); }
void store(Sector &s, size_t i, uint16_t v) { s[i] = uint8_t(v); s[i+1] = uint8_t(v >> 8); }
void store32(Sector &s, size_t i, uint32_t v) { store(s, i, v); store(s, i+2, v >> 16); }
uint32_t blocks(uint32_t bytes) { return bytes / 512 + (bytes % 512 != 0); }
uint64_t offset(uint32_t base, uint32_t n) { return (uint64_t(base) + n) * 512; }

constexpr auto crc_table() {
    std::array<uint16_t, 256> table{};
    for (unsigned i = 0; i < table.size(); ++i) {
        uint16_t v = i << 8;
        for (int b = 0; b < 8; ++b)
            v = uint16_t((v << 1) ^ ((v & 0x8000) ? 0x1021 : 0));
        table[i] = v;
    }
    return table;
}
uint16_t crc(const uint8_t *data, size_t len, uint16_t state = 0xffff) {
    static constexpr auto table = crc_table();
    for (size_t i = 0; i < len; ++i)
        state = uint16_t((state << 8) ^ table[(state >> 8) ^ data[i]]);
    return state;
}

std::array<Sector, 2> read_pair(const File &f, uint32_t base, uint32_t relative) {
    std::array<Sector, 2> pair;
    f.read(pair.data(), sizeof(pair), offset(base, relative));
    return pair;
}

bool newer(uint16_t second, uint16_t first) {
    const auto delta = uint16_t(second - first);
    if (delta == 0x8000) damaged();
    return delta != 0 && delta < 0x8000;
}

unsigned select(const std::array<Sector, 2> &s, const std::array<bool, 2> &ok,
                size_t generation, size_t meaningful) {
    if (!ok[0] && !ok[1]) damaged();
    if (!ok[0]) return 1;
    if (!ok[1]) return 0;
    if (word(s[0], generation) == word(s[1], generation) &&
        std::memcmp(s[0].data(), s[1].data(), meaningful)) damaged();
    return newer(word(s[1], generation), word(s[0], generation));
}

std::optional<std::string> disk_name(const Sector &s, size_t pos) {
    const auto *name = reinterpret_cast<const char *>(s.data() + pos);
    std::string raw(name, strnlen(name, 14));
    try {
        const auto normalized = archive_parts(from_cp866(raw));
        if (normalized.size() == 1 && normalized.front() == raw) return raw;
    } catch (const Error &) {}
    return std::nullopt;
}

uint16_t transfer(const File &input, uint64_t input_offset, const File *output,
                  uint64_t output_offset, uint32_t size, const Progress &progress) {
    std::array<uint8_t, 65536> data;
    uint16_t checksum = 0xffff;
    uint32_t done = 0;
    if (progress) progress(0);
    while (done < size) {
        uint32_t n = std::min<uint32_t>(size - done, data.size());
        input.read(data.data(), n, input_offset + done);
        checksum = crc(data.data(), n, checksum);
        if (output) output->write(data.data(), n, output_offset + done);
        if (progress) progress(n);
        done += n;
    }
    return checksum;
}

} // namespace

Volume::Volume(const File &file) : file_(file) {
    const auto bytes = file.info().st_size;
    if (bytes % 512 != 0) throw Error(Status::unknown, "Image is not sector-aligned");
    const uint64_t length = bytes / 512;
    if (length < 2) throw Error(Status::unknown, "Image is too short");
    const auto first = read_pair(file, 0, 0);
    // A raw volume's second superblock occupies the same LBA as a floppy's
    // first. Identify a raw header before attempting floppy geometry.
    const bool raw2 = !std::memcmp(first[0].data(), "DNF2", 4) &&
                      word(first[0], 4) == 2;
    const bool raw1 = !std::memcmp(first[0].data(), "DNFS", 4) &&
                      word(first[0], 12) == 1;
    const bool raw2mirror = !std::memcmp(first[1].data(), "DNF2", 4) &&
                            dword(first[1], 14) == length;
    bool mounted;
    if (raw2 || raw2mirror) mounted = load_v2(0, length);
    else if (raw1) mounted = load_v1(0, length, 1);
    else if (length <= 1600)
        mounted = load_v2(1, length) || load_v1(1, length, 2) ||
                  load_v2(1024, length) || load_v1(608, length, 1);
    else
        mounted = load_v2(1024, length) || load_v2(1, length) ||
                  load_v1(608, length, 1) || load_v1(1, length, 2);
    if (!mounted) throw Error(Status::unknown, "No DNFS filesystem");
    validate();
}

bool Volume::load_v2(uint32_t base, uint64_t length) {
    if (length < base + 2) return false;
    const auto s = read_pair(file_, base, 0);
    std::array<bool, 2> valid{};
    bool recognized = false;
    for (unsigned i = 0; i < 2; ++i) {
        const auto &h = s[i];
        if (std::memcmp(h.data(), "DNF2", 4)) continue;
        recognized = true;
        const auto slots = word(h, 10);
        const auto sectors = dword(h, 14);
        valid[i] = word(h, 4) == 2 && word(h, 6) && slots && slots <= 4096 &&
            word(h, 12) <= slots && sectors > 2U + 2U * slots &&
            sectors <= (base == 1 ? 1599U : 0x10000000U - base) &&
            sectors <= length - base && crc(h.data(), 18) == word(h, 18);
    }
    if (!recognized) return false;
    if (valid[0] && valid[1] && (word(s[0], 6) != word(s[1], 6) ||
        word(s[0], 10) != word(s[1], 10) || dword(s[0], 14) != dword(s[1], 14))) damaged();
    super_ = select(s, valid, 8, 18);
    const auto &h = s[super_];
    base_ = base; serial_ = word(h, 6); generation_ = word(h, 8);
    slots_ = word(h, 10); used_ = word(h, 12); sectors_ = dword(h, 14);
    records_.resize(used_ + 1);
    for (int id = 1; id <= used_; ++id) {
        const auto raw = read_pair(file_, base_, 2 * id);
        std::array<bool, 2> good{};
        for (unsigned i = 0; i < 2; ++i) {
            const auto &r = raw[i];
            if (word(r, 0) != 0x3245 || word(r, 2) != serial_ || word(r, 4) != id ||
                crc(r.data(), 36) != word(r, 36) || word(r, 8) > 3) continue;
            Entry e;
            e.generation = word(r, 6); e.kind = Kind(word(r, 8)); e.parent = word(r, 10);
            e.first = dword(r, 12); e.size = dword(r, 16); e.crc = word(r, 34);
            if (e.parent > used_ || e.parent == id) continue;
            if (e.size) {
                if (e.kind != Kind::file || e.first < 2U + 2U * slots_ ||
                    e.first >= sectors_ || blocks(e.size) > sectors_ - e.first) continue;
            } else if (e.first) continue;
            if (e.live()) {
                auto name = disk_name(r, 20);
                if (!name) continue;
                e.name = std::move(*name);
            }
            records_[id][i] = std::move(e);
            good[i] = true;
        }
        select(raw, good, 6, 36);
    }
    return true;
}

bool Volume::load_v1(uint32_t base, uint64_t length, uint16_t media) {
    if (length < base + 128) return false;
    const auto pair = read_pair(file_, base, 0);
    bool recognized = false;
    std::array<bool, 2> valid{};
    std::array<std::vector<Pair>, 2> catalogs;
    for (unsigned i = 0; i < 2; ++i) {
        const auto &s = pair[i];
        if (std::memcmp(s.data(), "DNFS", 4)) continue;
        recognized = true;
        if (word(s, 4) != 1 || word(s, 8) != 128 || !word(s, 10) ||
            word(s, 12) != media || word(s, 14) || crc(s.data(), 510) != word(s, 510)) continue;
        auto &items = catalogs[i];
        items.resize(1);
        std::set<uint16_t> identities;
        std::set<std::string> names;
        std::set<uint32_t> occupied;
        valid[i] = true;
        for (size_t pos = 16; pos < 16 + 16 * 24; pos += 24) {
            if (!s[pos]) continue;
            Entry e;
            const auto name = disk_name(s, pos);
            e.kind = Kind::file; e.first = word(s, pos+16); e.size = word(s, pos+18);
            e.crc = word(s, pos+20);
            if (!name || !names.insert(*name).second || s[pos+14] < 1 || s[pos+14] > 5 ||
                s[pos+15] > 1 || !word(s,pos+22) || !identities.insert(word(s,pos+22)).second ||
                e.size > 16384 || (e.size ? e.first < 6 || e.first + blocks(e.size) > 128 : e.first != 0)) {
                valid[i] = false;
                break;
            }
            e.name = *name;
            for (uint32_t n = 0; n < blocks(e.size); ++n)
                if (!occupied.insert(e.first + n).second) valid[i] = false;
            items.push_back({e, std::nullopt});
        }
    }
    if (!recognized) return false;
    const auto index = select(pair, valid, 6, 510);
    base_ = base; sectors_ = 128; legacy_ = true;
    records_ = std::move(catalogs[index]);
    used_ = records_.size() - 1;
    return true;
}

unsigned Volume::active(int id) const {
    const auto &p = records_.at(id);
    if (!p[0]) return 1;
    return p[1] && newer(p[1]->generation, p[0]->generation);
}

void Volume::validate() const {
    std::set<std::pair<int, std::string>> names;
    std::vector<Range> ranges;
    for (int id = 1; id <= used_; ++id) {
        const auto &e = entry(id);
        if (!e.live()) continue;
        if (!names.emplace(e.parent, e.name).second) damaged();
        if (e.size) ranges.emplace_back(e.first, e.first + blocks(e.size));
        unsigned depth = 0;
        size_t path_length = e.name.size();
        for (int p = e.parent; p; p = entry(p).parent) {
            if (++depth > used_ || entry(p).kind != Kind::dir) damaged();
            path_length += 1 + entry(p).name.size();
            if (path_length >= 1024) throw Error(Status::buffer, "Path exceeds WCX header size");
        }
    }
    std::sort(ranges.begin(), ranges.end());
    for (size_t i = 1; i < ranges.size(); ++i)
        if (ranges[i].first < ranges[i-1].second) damaged();
}

std::vector<Member> Volume::members() const {
    std::vector<Member> result;
    for (int id = 1; id <= used_; ++id) {
        const auto &e = entry(id);
        if (!e.live()) continue;
        std::string path = e.name;
        for (int p = e.parent; p; p = entry(p).parent) path = join(entry(p).name, path);
        result.push_back({id, from_cp866(path), e});
    }
    return result;
}

int Volume::child(int parent, const std::string &name) const {
    for (int i = 1; i <= used_; ++i) {
        const auto &e = entry(i);
        if (e.live() && e.parent == parent && e.name == name) return i;
    }
    return -1;
}
int Volume::find(const std::vector<std::string> &parts) const {
    int id = 0;
    for (const auto &name : parts) {
        id = child(id, name);
        if (id < 0) break;
    }
    return id;
}

int Volume::allocate_id() const {
    for (int i = 1; i <= used_; ++i)
        if (entry(i).kind == Kind::deleted) return i;
    if (used_ == slots_) throw Error(Status::full, "Directory has no free slots");
    return used_ + 1;
}

uint32_t Volume::allocate_extent(uint32_t bytes) const {
    if (!bytes) return 0;
    const auto count = blocks(bytes);
    std::vector<Range> ranges;
    for (const auto &p : records_) for (const auto &e : p)
        if (e && e->size) ranges.emplace_back(e->first, e->first + blocks(e->size));
    std::sort(ranges.begin(), ranges.end());
    uint32_t cursor = 2 + 2 * slots_;
    for (auto [first, last] : ranges) {
        if (first >= cursor && count <= first - cursor) return cursor;
        cursor = std::max(cursor, last);
    }
    if (count > sectors_ - cursor) throw Error(Status::full, "No contiguous space for file");
    return cursor;
}

void Volume::publish(int id, Entry e) {
    const bool fresh = id > used_;
    const unsigned copy = fresh ? 0 : active(id) ^ 1;
    e.generation = fresh ? 1 : uint16_t(entry(id).generation + 1);
    Sector r{};
    store(r,0,0x3245); store(r,2,serial_); store(r,4,id); store(r,6,e.generation);
    store(r,8,uint16_t(e.kind)); store(r,10,e.parent); store32(r,12,e.first); store32(r,16,e.size);
    std::copy(e.name.begin(), e.name.end(), r.begin()+20);
    store(r,34,e.crc); store(r,36,crc(r.data(),36));
    file_.write(r.data(), r.size(), offset(base_, 2*id + copy));
    if (fresh) {
        file_.write(r.data(), r.size(), offset(base_, 2*id + 1));
        records_.push_back({e, e});
        used_ = id;
        ++generation_;
        super_ ^= 1;
        Sector h{};
        std::memcpy(h.data(),"DNF2",4);
        store(h,4,2); store(h,6,serial_); store(h,8,generation_); store(h,10,slots_);
        store(h,12,used_); store32(h,14,sectors_); store(h,18,crc(h.data(),18));
        file_.write(h.data(), h.size(), offset(base_, super_));
    } else records_[id][copy] = std::move(e);
}

bool Volume::protected_entry(int id) const {
    for (; id > 0; id = entry(id).parent) {
        const auto &e = entry(id);
        if (e.name == "CORE" && e.parent && entry(e.parent).name == "SYSTEM" &&
            entry(e.parent).parent == 0) return true;
    }
    return false;
}
void Volume::check_writable(int id) const {
    if (legacy_ || protected_entry(id)) throw Error(Status::unsupported, "Read-only entry");
}

int Volume::mkdirs(const std::vector<std::string> &parts) {
    int parent = 0;
    for (const auto &name : parts) {
        int id = child(parent, name);
        if (id < 0) {
            check_writable(parent);
            id = allocate_id();
            Entry e;
            e.kind = Kind::dir; e.parent = parent; e.name = name;
            publish(id, std::move(e));
        } else if (entry(id).kind != Kind::dir) throw Error(Status::data, "Expected a directory");
        parent = id;
    }
    return parent;
}

void Volume::put(int parent, const std::string &name, const File &input, const Progress &progress) {
    check_writable(parent);
    int id = child(parent, name);
    if (id < 0) id = allocate_id();
    else if (entry(id).kind != Kind::file) throw Error(Status::data, "A directory has this name");
    const auto size = input.info().st_size;
    if (uint64_t(size) > UINT32_MAX) throw Error(Status::full, "File exceeds DNFS size field");
    Entry e;
    e.kind = Kind::file; e.parent = parent; e.name = name; e.size = uint32_t(size);
    e.first = allocate_extent(e.size);
    e.crc = transfer(input, 0, &file_, offset(base_, e.first), e.size, progress);
    if (e.size % 512) {
        Sector zeros{};
        file_.write(zeros.data(), 512 - e.size % 512, offset(base_, e.first) + e.size);
    }
    extract(e, nullptr, {});
    publish(id, std::move(e));
}

void Volume::remove(int id, bool tree) {
    if (id < 1 || id > used_ || !entry(id).live()) throw Error(Status::data, "Missing entry");
    check_writable(id);
    if (!entry(id).parent && entry(id).name == "SYSTEM" && entry(id).kind == Kind::dir)
        throw Error(Status::unsupported, "System directory is protected");
    std::vector<int> nodes{id};
    for (size_t n = 0; n < nodes.size(); ++n) {
        if (entry(nodes[n]).kind != Kind::dir) continue;
        for (int i = 1; i <= used_; ++i) if (entry(i).live() && entry(i).parent == nodes[n]) {
            if (!tree) throw Error(Status::data, "Directory is not empty");
            check_writable(i);
            nodes.push_back(i);
        }
    }
    for (auto p = nodes.rbegin(); p != nodes.rend(); ++p) {
        Entry deleted;
        deleted.kind = entry(*p).kind == Kind::dir ? Kind::retired : Kind::deleted;
        publish(*p, deleted);
    }
}

void Volume::extract(const Entry &e, const File *output, const Progress &progress) const {
    if (e.kind != Kind::file) return;
    if (transfer(file_, offset(base_, e.first), output, 0, e.size, progress) != e.crc)
        throw Error(Status::data, "File CRC mismatch");
}

bool detects_image(const std::string &path) {
    auto file = File::open(path, O_RDONLY);
    Volume volume(file);
    return true;
}
} // namespace neodia
