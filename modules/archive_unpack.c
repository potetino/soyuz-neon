#include "abi.h"
#include "archive.h"
#include "v2_file.h"

static ArchiveJob job;
static ArchiveEntry header;
static u8 buffer[SECTOR_BYTES], block[SECTOR_BYTES];
static u16 folders[ARCHIVE_DEPTH + 1];
static u32 read_bytes, decoded;
static u16 filled, at, archive_crc, crc, staging;
static u8 depth, active, decoding, started, root_seen;

static u16 read(void *dest, u16 size)
{
    u8 *out = dest;
    while (size) {
        if (at == filled) {
            u32 left = job.source.bytes - read_bytes;
            if (!left)
                return DN_FORMAT;
            filled = left > SECTOR_BYTES ? SECTOR_BYTES : left;
            VolumeRequest r = {.id = job.source.id, .offset = read_bytes, .count = filled,
                               .buffer = abi_mailbox.buffer.bytes};
            u16 status = volume_call(V2_READ, &r);
            if (status || r.count != filled)
                return status ? status : DN_STALE;
            memcpy(buffer, r.buffer, filled);
            archive_crc = crc16(archive_crc, buffer, filled);
            read_bytes += filled;
            at = 0;
        }
        u16 n = filled - at;
        if (n > size)
            n = size;
        memcpy(out, buffer + at, n);
        out += n;
        at += n;
        size -= n;
    }
    return DN_OK;
}

static u16 decode(u16 length, u16 size)
{
    u16 stored = length & ~ARCHIVE_RAW;
    if (length & ARCHIVE_RAW)
        return stored == size ? read(block, size) : DN_FORMAT;
    if (!stored || stored >= size)
        return DN_FORMAT;
    u16 at_output = 0;
    while (stored) {
        u8 code;
        u16 status = read(&code, 1);
        if (status)
            return status;
        --stored;
        u16 n = (code & 127) + 1;
        if (n > size - at_output)
            return DN_FORMAT;
        if (code & 128) {
            u8 value;
            if (!stored)
                return DN_FORMAT;
            status = read(&value, 1);
            if (status)
                return status;
            --stored;
            memset(block + at_output, value, n);
        } else {
            if (n > stored)
                return DN_FORMAT;
            status = read(block + at_output, n);
            if (status)
                return status;
            stored -= n;
        }
        at_output += n;
    }
    return at_output == size ? DN_OK : DN_FORMAT;
}

static u16 finish_file(void)
{
    decoding = 0;
    if (crc != header.crc)
        return DN_CRC;
    u16 status = job.check_only ? DN_OK : volume_call(V2_PUBLISH, 0);
    return status ? status : DN_BUSY;
}

static u16 chunk(void)
{
    u32 left = header.length - decoded;
    u16 size = left > SECTOR_BYTES ? SECTOR_BYTES : left;
    u16 length;
    u16 status = read(&length, sizeof(length));
    if (!status)
        status = decode(length, size);
    if (!status && !job.check_only) {
        memcpy(abi_mailbox.buffer.bytes, block, size);
        VolumeRequest r = {.count = size, .buffer = abi_mailbox.buffer.bytes};
        status = volume_call(V2_WRITE, &r);
    }
    if (status)
        return status;
    crc = crc16(crc, block, size);
    decoded += size;
    return decoded == header.length ? finish_file() : DN_BUSY;
}

static u16 start(void)
{
    char signature[4];
    u16 status = read(signature, sizeof(signature));
    if (status || memcmp(signature, "DAR1", sizeof(signature)))
        return status ? status : DN_FORMAT;
    if (!job.check_only) {
        char temporary[] = "UNPKTMP0";
        VolumeRequest root;
        do {
            status = v2_named(job.parent, temporary, V2_MKDIR, &root);
        } while (status == DN_EXISTS && temporary[7]++ < '9');
        if (status)
            return status;
        staging = folders[0] = root.id;
    }
    started = 1;
    return DN_BUSY;
}

static u16 publish(void)
{
    if (!root_seen || read_bytes != job.source.bytes || at != filled)
        return DN_FORMAT;
    if (archive_crc != job.source.crc)
        return DN_CRC;
    if (!job.check_only) {
        VolumeRequest output = {.id = staging};
        text_copy(output.name, job.name, sizeof(output.name));
        u16 status = volume_call(V2_RENAME, &output);
        if (status)
            return status;
    }
    active = 0;
    staging = 0;
    return DN_DONE;
}

static u16 step(void)
{
    if (!active)
        return DN_INVALID;
    if (!started)
        return start();
    if (decoding)
        return chunk();
    u16 status = read(&header, sizeof(header));
    if (status)
        return status;
    if (!header.kind) {
        ArchiveEntry zero = {0};
        return memcmp(&header, &zero, sizeof(header)) ? DN_FORMAT : publish();
    }
    if (!fs_name(header.name) || header.depth > depth || header.depth > ARCHIVE_DEPTH ||
        (root_seen && !header.depth))
        return DN_FORMAT;
    root_seen = 1;
    u16 parent = folders[header.depth];
    depth = header.depth;
    if (header.kind == V2_DIRECTORY) {
        if (depth == ARCHIVE_DEPTH || header.length || header.crc != CRC_START)
            return DN_FORMAT;
        ++depth;
        if (!job.check_only) {
            VolumeRequest child;
            status = v2_named(parent, header.name, V2_MKDIR, &child);
            if (status)
                return status;
            folders[depth] = child.id;
        }
        return DN_BUSY;
    }
    if (header.kind != V2_FILE)
        return DN_FORMAT;
    if (!job.check_only) {
        VolumeRequest file = {.bytes = header.length};
        status = v2_named(parent, header.name, V2_BEGIN, &file);
        if (status)
            return status;
    }
    crc = CRC_START;
    decoded = 0;
    decoding = 1;
    return header.length ? DN_BUSY : finish_file();
}

static u16 cancel(void)
{
    if (active && !job.check_only)
        volume_call(V2_CANCEL, 0);
    active = 0;
    u16 status = v2_discard_tree(staging);
    staging = 0;
    return status ? status : DN_CANCELLED;
}

u16 module_main(u16 op, void *arg)
{
    if (op == ARCHIVE_BEGIN) {
        if (active)
            return DN_BUSY;
        job = *(const ArchiveJob *)arg;
        read_bytes = filled = at = staging = depth = started = decoding = root_seen = 0;
        archive_crc = CRC_START;
        active = 1;
        return DN_OK;
    }
    if (op == ARCHIVE_CANCEL)
        return cancel();
    if (op == ARCHIVE_STEP) {
        u16 status = step();
        if (status != DN_BUSY && status != DN_DONE)
            cancel();
        return status;
    }
    return DN_INVALID;
}
