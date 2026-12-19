#include "abi.h"
#include "archive.h"
#include "v2_file.h"

typedef struct { u16 parent, cursor; } Folder;

static ArchiveJob job;
static VolumeRequest current;
static Folder path[ARCHIVE_DEPTH];
static u8 raw[SECTOR_BYTES], packed[SECTOR_BYTES], stream[SECTOR_BYTES];
static u32 total, counted, file_offset;
static u16 buffered, checksum;
static u8 pass, depth, writing, archive_started, file_active;

static u16 flush(void)
{
    memcpy(abi_mailbox.buffer.bytes, stream, buffered);
    VolumeRequest out = {.buffer = abi_mailbox.buffer.bytes, .count = buffered};
    u16 status = volume_call(V2_WRITE, &out);
    if (!status)
        buffered = 0;
    return status;
}

static u16 emit(const void *data, u16 size)
{
    if (size > 0xffffffffUL - total)
        return DN_FULL;
    total += size;
    if (!writing)
        return DN_OK;
    if (total > counted)
        return DN_STALE;
    const u8 *bytes = data;
    while (size) {
        u16 n = SECTOR_BYTES - buffered;
        if (n > size)
            n = size;
        memcpy(stream + buffered, bytes, n);
        buffered += n;
        bytes += n;
        size -= n;
        if (buffered == SECTOR_BYTES) {
            u16 status = flush();
            if (status)
                return status;
        }
    }
    return DN_OK;
}

static u16 repeating(const u8 *at, u16 left)
{
    u16 n = 1;
    while (n < left && n < 128 && at[n] == *at)
        ++n;
    return n;
}

static u16 compress(u16 size)
{
    u16 in = 0, out = 0;
    while (in < size) {
        u16 run = repeating(raw + in, size - in);
        if (run >= 3) {
            if (out + 2 >= size)
                return size;
            packed[out++] = (run - 1) | 0x80;
            packed[out++] = raw[in];
            in += run;
        } else {
            u16 start = in++;
            while (in < size && in - start < 128 && repeating(raw + in, size - in) < 3)
                ++in;
            u16 n = in - start;
            if (out + n + 1 >= size)
                return size;
            packed[out++] = n - 1;
            memcpy(packed + out, raw + start, n);
            out += n;
        }
    }
    return out;
}

static u16 chunk(void)
{
    u32 left = current.bytes - file_offset;
    u16 size = left > SECTOR_BYTES ? SECTOR_BYTES : left;
    VolumeRequest data = {.id = current.id, .offset = file_offset, .count = size,
                          .buffer = abi_mailbox.buffer.bytes};
    u16 status = volume_call(V2_READ, &data);
    if (status || data.count != size)
        return status ? status : DN_STALE;
    memcpy(raw, data.buffer, size);
    checksum = crc16(checksum, raw, size);
    u16 length = compress(size);
    u16 packet_size = length == size ? length | ARCHIVE_RAW : length;
    status = emit(&packet_size, sizeof(packet_size));
    if (!status)
        status = emit(length == size ? raw : packed, length);
    if (status)
        return status;
    file_offset += size;
    if (file_offset == current.bytes) {
        file_active = 0;
        if (checksum != current.crc)
            return DN_CRC;
    }
    return DN_BUSY;
}

static u16 entry(const VolumeRequest *item)
{
    ArchiveEntry header = {.kind = item->kind, .depth = depth, .crc = item->crc, .length = item->bytes};
    text_copy(header.name, item->name, sizeof(header.name));
    u16 status = emit(&header, sizeof(header));
    if (status)
        return status;
    if (item->kind == V2_DIRECTORY) {
        if (depth == ARCHIVE_DEPTH)
            return DN_FULL;
        path[depth++] = (Folder){.parent = item->id};
    } else if (item->bytes) {
        file_active = 1;
        current = *item;
        file_offset = 0;
        checksum = CRC_START;
    } else if (item->crc != CRC_START) {
        return DN_CRC;
    }
    return DN_BUSY;
}

static u16 finish(void)
{
    ArchiveEntry end = {0};
    u16 status = emit(&end, sizeof(end));
    if (status)
        return status;
    if (!writing) {
        counted = total;
        VolumeRequest output = {.bytes = total};
        status = v2_named(job.parent, job.name, V2_BEGIN, &output);
        if (status)
            return status;
        writing = 1;
        archive_started = 0;
        total = 0;
        return DN_BUSY;
    }
    if (counted != total)
        return DN_STALE;
    if (buffered)
        status = flush();
    if (!status)
        status = volume_call(V2_PUBLISH, 0);
    if (!status) {
        pass = writing = 0;
        return DN_DONE;
    }
    return status;
}

static u16 step(void)
{
    if (!pass)
        return DN_INVALID;
    if (!archive_started) {
        u16 status = emit("DAR1", 4);
        if (status)
            return status;
        archive_started = 1;
        return entry(&job.source);
    }
    if (file_active)
        return chunk();
    if (!depth)
        return finish();
    Folder *frame = &path[depth - 1];
    VolumeRequest item = {.id = frame->cursor, .parent = frame->parent};
    u16 status = volume_call(V2_NEXT, &item);
    if (status == DN_MISSING) {
        --depth;
        return DN_BUSY;
    }
    if (status)
        return status;
    frame->cursor = item.id;
    return entry(&item);
}

static void cancel(void)
{
    if (writing)
        volume_call(V2_CANCEL, 0);
    pass = writing = 0;
}

u16 module_main(u16 op, void *arg)
{
    if (op == ARCHIVE_BEGIN) {
        if (pass)
            return DN_BUSY;
        job = *(const ArchiveJob *)arg;
        total = counted = 0;
        depth = writing = archive_started = file_active = 0;
        buffered = 0;
        pass = 1;
        return DN_OK;
    }
    if (op == ARCHIVE_CANCEL) {
        cancel();
        return DN_CANCELLED;
    }
    if (op == ARCHIVE_STEP) {
        u16 status = step();
        if (status != DN_BUSY && status != DN_DONE)
            cancel();
        return status;
    }
    return DN_INVALID;
}
