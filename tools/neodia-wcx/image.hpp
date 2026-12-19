#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include <sys/stat.h>

namespace neodia {

enum class Status {
    data = 12, damaged = 13, unknown = 14, open = 15, create = 16,
    read = 18, write = 19, buffer = 20, abort = 21, full = 23, unsupported = 24,
};

struct Error : std::runtime_error {
    Status status;
    Error(Status code, const std::string &reason) : std::runtime_error(reason), status(code) {}
};

class File {
    int fd_ = -1;
public:
    File() = default;
    explicit File(int fd) : fd_(fd) {}
    File(File &&other) noexcept;
    File &operator=(File &&other) noexcept;
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    ~File();

    static File open(const std::string &path, int flags);
    struct stat info() const;
    int get() const { return fd_; }
    void read(void *data, size_t length, uint64_t offset) const;
    void write(const void *data, size_t length, uint64_t offset) const;
    void sync() const;
};

// All paths passed to Volume contain normalised CP866 components.
std::vector<std::string> relative_parts(const std::string &path);
std::vector<std::string> archive_parts(const std::string &name);
std::string from_cp866(const std::string &bytes);
std::string from_utf16(const std::u16string &text);
std::u16string to_utf16(const std::string &text);
std::string join(const std::string &directory, const std::string &name);

using Progress = std::function<void(uint32_t)>;
enum class Kind : uint16_t { deleted, file, dir, retired };

struct Entry {
    Kind kind = Kind::deleted;
    uint16_t parent = 0, generation = 0;
    uint32_t first = 0, size = 0;
    uint16_t crc = 0xffff;
    std::string name;
    bool live() const { return kind == Kind::file || kind == Kind::dir; }
};

struct Member {
    int id;
    std::string path;
    Entry entry;
};

class Volume {
    using Pair = std::array<std::optional<Entry>, 2>;
    const File &file_;
    uint32_t base_ = 0, sectors_ = 0;
    uint16_t serial_ = 0, generation_ = 0, slots_ = 0, used_ = 0;
    unsigned super_ = 0;
    bool legacy_ = false;
    std::vector<Pair> records_;

    bool load_v2(uint32_t base, uint64_t blocks);
    bool load_v1(uint32_t base, uint64_t blocks, uint16_t media);
    void validate() const;
    unsigned active(int id) const;
    int child(int parent, const std::string &name) const;
    int allocate_id() const;
    uint32_t allocate_extent(uint32_t bytes) const;
    void publish(int id, Entry entry);
    bool protected_entry(int id) const;
    void check_writable(int id) const;

public:
    explicit Volume(const File &file);
    const Entry &entry(int id) const { return *records_.at(id)[active(id)]; }
    std::vector<Member> members() const;
    int find(const std::vector<std::string> &parts) const;
    int mkdirs(const std::vector<std::string> &parts);
    void put(int parent, const std::string &name, const File &input, const Progress &progress);
    void remove(int id, bool tree);
    void extract(const Entry &entry, const File *output, const Progress &progress) const;
    bool read_only() const { return legacy_; }
};

// A write builds a sibling copy on the same volume and publishes via rename.
// The source stays open and locked until the replacement is complete.
class Transaction {
    std::string path_, directory_, stage_;
    File source_, copy_;
    struct stat initial_{};
    void cleanup() noexcept;
public:
    explicit Transaction(const std::string &path);
    Transaction(const Transaction &) = delete;
    Transaction &operator=(const Transaction &) = delete;
    ~Transaction();
    const File &copy() const { return copy_; }
    void commit();
};

void extract_file(const Volume &volume, const Entry &entry,
                  const std::string &destination, const Progress &progress);
bool detects_image(const std::string &path);

} // namespace neodia
