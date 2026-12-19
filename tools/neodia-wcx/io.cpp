#include "image.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <sys/file.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/clonefile.h>
#endif

namespace neodia {
namespace {

[[noreturn]] void io_error(Status status, const char *operation) {
    throw Error(status, std::string(operation) + ": " + std::strerror(errno));
}

std::string directory_of(const std::string &path) {
    const auto slash = path.rfind('/');
    if (slash == std::string::npos) return ".";
    return slash == 0 ? "/" : path.substr(0, slash);
}

bool same_file(const struct stat &left, const struct stat &right) {
#ifdef __APPLE__
    const auto &lm = left.st_mtimespec, &rm = right.st_mtimespec;
    const auto &lc = left.st_ctimespec, &rc = right.st_ctimespec;
#else
    const auto &lm = left.st_mtim, &rm = right.st_mtim;
    const auto &lc = left.st_ctim, &rc = right.st_ctim;
#endif
    return left.st_dev == right.st_dev && left.st_ino == right.st_ino &&
           left.st_size == right.st_size && lm.tv_sec == rm.tv_sec &&
           lm.tv_nsec == rm.tv_nsec && lc.tv_sec == rc.tv_sec && lc.tv_nsec == rc.tv_nsec;
}

} // namespace

File::File(File &&other) noexcept : fd_(other.fd_) { other.fd_ = -1; }

File &File::operator=(File &&other) noexcept {
    if (this != &other) {
        if (fd_ >= 0) ::close(fd_);
        fd_ = other.fd_;
        other.fd_ = -1;
    }
    return *this;
}

File::~File() { if (fd_ >= 0) ::close(fd_); }

File File::open(const std::string &path, int flags) {
    File file(::open(path.c_str(), flags | O_NONBLOCK | O_CLOEXEC, 0600));
    if (file.get() < 0) io_error(flags & O_CREAT ? Status::create : Status::open, "open");
    if (!S_ISREG(file.info().st_mode))
        throw Error(Status::unsupported, "Only regular files are supported");
    return file;
}

struct stat File::info() const {
    struct stat result{};
    if (fstat(fd_, &result) < 0) io_error(Status::read, "fstat");
    return result;
}

void File::read(void *data, size_t length, uint64_t offset) const {
    auto *out = static_cast<unsigned char *>(data);
    while (length) {
        const auto n = pread(fd_, out, length, static_cast<off_t>(offset));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) io_error(Status::read, "pread");
        if (n == 0) throw Error(Status::read, "Unexpected end of file");
        length -= n;
        out += n;
        offset += n;
    }
}

void File::write(const void *data, size_t length, uint64_t offset) const {
    auto *in = static_cast<const unsigned char *>(data);
    while (length) {
        const auto n = pwrite(fd_, in, length, static_cast<off_t>(offset));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) io_error(Status::write, "pwrite");
        if (n == 0) throw Error(Status::write, "Short write");
        length -= n;
        in += n;
        offset += n;
    }
}

void File::sync() const {
    if (fsync(fd_) < 0) io_error(Status::write, "fsync");
}

Transaction::Transaction(const std::string &name) {
    const std::unique_ptr<char, decltype(&std::free)> resolved(realpath(name.c_str(), nullptr), &std::free);
    if (!resolved) io_error(Status::open, "realpath");
    path_ = resolved.get();
    source_ = File::open(path_, O_RDWR | O_NOFOLLOW);
    if (flock(source_.get(), LOCK_EX | LOCK_NB) < 0)
        io_error(Status::write, "Image is busy");
    initial_ = source_.info();
    // Check the format before reserving space for a copy.
    if (Volume(source_).read_only())
        throw Error(Status::unsupported, "DNFS v1 images are read-only");

    auto pattern = join(directory_of(path_), ".neodia-wcx-XXXXXX");
    if (!mkdtemp(pattern.data())) io_error(Status::create, "mkdtemp");
    directory_ = std::move(pattern);
    try {
        stage_ = join(directory_, "image");
#ifdef __APPLE__
        if (fclonefileat(source_.get(), AT_FDCWD, stage_.c_str(), 0) == 0) {
            copy_ = File::open(stage_, O_RDWR | O_NOFOLLOW);
            return;
        }
#endif
        copy_ = File::open(stage_, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW);
        auto buffer = std::make_unique<unsigned char[]>(1024 * 1024);
        const auto bytes = static_cast<uint64_t>(initial_.st_size);
        for (uint64_t offset = 0; offset < bytes;) {
            const size_t count = std::min<uint64_t>(1024 * 1024, bytes - offset);
            source_.read(buffer.get(), count, offset);
            // Preserve holes when the filesystem cannot clone the image.
            if (std::any_of(buffer.get(), buffer.get() + count, [](auto c) { return c != 0; }))
                copy_.write(buffer.get(), count, offset);
            offset += count;
        }
        if (ftruncate(copy_.get(), initial_.st_size) < 0 ||
            fchmod(copy_.get(), initial_.st_mode & 0777) < 0)
            io_error(Status::write, "Preserving image size or permissions");
    } catch (...) {
        cleanup();
        throw;
    }
}

void Transaction::cleanup() noexcept {
    if (!stage_.empty()) unlink(stage_.c_str());
    if (!directory_.empty()) rmdir(directory_.c_str());
}

Transaction::~Transaction() { cleanup(); }

void Transaction::commit() {
    // Reload the completed copy before exposing it to Double Commander or the emulator.
    const Volume checked(copy_);
    copy_.sync();
    struct stat current{};
    if (lstat(path_.c_str(), &current) < 0 || !same_file(current, initial_))
        throw Error(Status::write, "The original image changed during editing");
    if (rename(stage_.c_str(), path_.c_str()) < 0) io_error(Status::write, "rename");
    stage_.clear();
    File dir(::open(directory_of(path_).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    // The rename has already committed. Some filesystems do not support directory fsync.
    if (dir.get() >= 0) (void)fsync(dir.get());
}

void extract_file(const Volume &volume, const Entry &entry,
                  const std::string &destination, const Progress &progress) {
    auto stage = join(directory_of(destination), ".neodia-extract-XXXXXX");
    File output(mkstemp(stage.data()));
    if (output.get() < 0) io_error(Status::create, "Creating an extracted file");
    try {
        volume.extract(entry, &output, progress);
        output.sync();
        if (rename(stage.c_str(), destination.c_str()) < 0)
            io_error(Status::write, "Publishing an extracted file");
    } catch (...) {
        unlink(stage.c_str());
        throw;
    }
}

} // namespace neodia
