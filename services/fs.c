#include "volume2.h"
#include "file_names.h"

static u16 health[VOLUME_COUNT] = {DN_UNSUPPORTED, DN_UNSUPPORTED, DN_UNSUPPORTED};
static Block scratch;
static struct {
    FileRef source;
    u16 at, crc;
    u8 active;
} job;

u8 fs_name(const char *name)
{
    u8 part = 0, dot = 0;
    for (u8 i = 0; i < NAME_CAP; ++i) {
        u8 c = name[i];
        if (!c)
            return part > 0;
        if (c == '.' && !dot && part) {
            part = 0;
            dot = 1;
            continue;
        }
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
              (c >= 0x80 && c <= 0x9f) || c == 0xf0))
            return 0;
        if (++part > (dot ? 3 : 8))
            return 0;
    }
    return 0;
}

u16 fs_mount(u8 device)
{
    if (device >= VOLUME_COUNT)
        return DN_INVALID;
    VolumeRequest info;
    u16 status = volume_on(device, V2_MOUNT, &info);
    health[device] = status;
    ui_operation("ТОМ", device == PRIMARY ? "IDE/CF" : device == FD0_VOLUME ? "FD0" : "FD1", status);
    return status;
}

u16 fs_health(u8 device)
{
    return device < VOLUME_COUNT ? health[device] : DN_INVALID;
}

static u16 request(u8 device, u16 op, VolumeRequest *item)
{
    u16 status = volume_on(device, op, item);
    if (status == DN_NO_MEDIA) {
        status = fs_mount(device);
        if (!status)
            status = volume_on(device, op, item);
    }
    return status;
}

static u8 file_type(const char *name)
{
    if (text_equal(name, "MAYAK.DNA") || text_equal(name, "ORBITA.DNA") ||
        text_equal(name, "МАЯК.ИГР") || text_equal(name, "ОРБИТА.ИГР"))
        return FT_GAME;
    while (*name && *name != '.')
        ++name;
    if (text_equal(name, ".DNX") || text_equal(name, ".DNA") || text_equal(name, ".ДНК"))
        return FT_APP;
    if (text_equal(name, ".DRV"))
        return FT_DRIVER;
    return FT_TEXT;
}

static u16 reference(u8 device, const VolumeRequest *item, FileRef *ref)
{
    if (item->kind != V2_FILE || item->bytes > 65535UL)
        return DN_MISSING;
    ref->volume = device;
    ref->serial = item->serial;
    ref->file = (File){.type = file_type(item->name), .parent = item->parent,
                       .length = item->bytes, .crc = item->crc, .id = item->id};
    text_copy(ref->file.name, item->name, NAME_CAP);
    if (device == PRIMARY && item->parent == V2_CORE && !text_equal(item->name, "HELLO.TXT")) {
        ref->file.flags = FF_SYSTEM;
        ref->file.type = FT_SYSTEM;
    }
    return DN_OK;
}

u16 fs_next_reference(u8 device, u16 *after, FileRef *ref)
{
    VolumeRequest item = {.id = *after};
    u16 status;
    while (!(status = request(device, V2_NEXT, &item))) {
        if (item.kind != V2_FILE || item.bytes > 65535UL)
            continue;
        *after = item.id;
        return reference(device, &item, ref);
    }
    return status;
}

u16 fs_reference(u8 device, u8 slot, FileRef *ref)
{
    u16 after = 0, status;
    do {
        status = fs_next_reference(device, &after, ref);
    } while (!status && slot--);
    return status;
}

static u16 find(u8 device, u16 parent, const char *name, VolumeRequest *item)
{
    item->parent = parent;
    text_copy(item->name, name, NAME_CAP);
    return request(device, V2_FIND, item);
}

u16 fs_lookup_at(u16 parent, const char *name, FileRef *ref)
{
    VolumeRequest item;
    u16 status = find(PRIMARY, parent, name, &item);
    return status ? status : reference(PRIMARY, &item, ref);
}

static u16 lookup(u8 device, const char *name, FileRef *ref)
{
    VolumeRequest item;
    u16 status = device == PRIMARY ? find(device, V2_CORE, name, &item) : DN_MISSING;
    if (status == DN_MISSING)
        status = find(device, 0, name, &item);
    return status ? status : reference(device, &item, ref);
}

u16 fs_lookup(u8 device, const char *name, FileRef *ref)
{
    if (!fs_name(name))
        return DN_INVALID;
    u16 status = lookup(device, name, ref);
    if (status != DN_MISSING)
        return status;
    for (u8 i = 0; i < sizeof(file_aliases) / sizeof(file_aliases[0]); ++i) {
        if (text_equal(name, file_aliases[i][0]))
            return lookup(device, file_aliases[i][1], ref);
        if (text_equal(name, file_aliases[i][1]))
            return lookup(device, file_aliases[i][0], ref);
    }
    return DN_MISSING;
}

u16 fs_check(const FileRef *ref)
{
    FileRef actual;
    u16 status = fs_ref_id(ref->volume, ref->file.id, &actual);
    if (status == DN_MISSING)
        return DN_STALE;
    if (status)
        return status;
    return ref->serial != actual.serial || memcmp(&ref->file, &actual.file, sizeof(File)) ?
        DN_STALE : DN_OK;
}

u16 fs_ref_id(u8 device, u16 id, FileRef *ref)
{
    VolumeRequest item = {.id = id};
    u16 status = request(device, V2_GET, &item);
    return status ? status : reference(device, &item, ref);
}

u16 fs_read(const FileRef *ref, u16 pos, void *buf, u16 len)
{
    if (pos > ref->file.length || len > ref->file.length - pos)
        return DN_INVALID;
    u16 status = fs_check(ref);
    u8 *out = buf;
    VolumeRequest item = {.id = ref->file.id, .offset = pos, .buffer = &scratch};
    while (!status && len) {
        u16 n = len < SECTOR_BYTES ? len : SECTOR_BYTES;
        item.count = n;
        status = volume_on(ref->volume, V2_READ, &item);
        if (status || item.count != n)
            return status ? status : DN_IO;
        if (out != scratch.bytes)
            memcpy(out, &scratch, n);
        out += n;
        item.offset += n;
        len -= n;
    }
    return status;
}

u16 fs_load(const FileRef *ref, void *buf, u16 capacity)
{
    if (ref->file.length > capacity)
        return DN_INVALID;
    u16 status = fs_read(ref, 0, buf, ref->file.length);
    if (!status && crc16(CRC_START, buf, ref->file.length) != ref->file.crc)
        return DN_CRC;
    return status;
}

u16 fs_free(void)
{
    VolumeRequest item;
    if (request(PRIMARY, V2_INFO, &item))
        return 0;
    return item.offset > 65535UL ? 65535u : (u16)item.offset;
}

u16 fs_prepare(Edit *edit, const FileRef *ref, const char *target, u8 destination)
{
    if (safe_mode)
        return DN_READ_ONLY;
    if (job.active)
        return DN_BUSY;
    if (!fs_name(target))
        return DN_INVALID;
    u16 status = fs_check(ref);
    if (status)
        return status;
    if (ref->file.flags & FF_SYSTEM)
        return DN_DENIED;
    memset(edit, 0, sizeof(*edit));
    edit->source = *ref;
    edit->destination = destination;
    text_copy(edit->target, target, NAME_CAP);
    FileRef existing;
    status = fs_lookup(destination, target, &existing);
    if (status == DN_MISSING)
        return DN_OK;
    if (!status) {
        if (existing.file.flags & FF_SYSTEM)
            return DN_DENIED;
        edit->overwrite = 1;
        edit->previous = existing.file;
        edit->serial = existing.serial;
    }
    return status;
}

static u16 check_edit(const Edit *edit)
{
    u16 status = fs_check(&edit->source);
    if (status)
        return status;
    FileRef target;
    status = fs_lookup(edit->destination, edit->target, &target);
    if (!edit->overwrite && status == DN_MISSING)
        return DN_OK;
    if (!status && edit->overwrite && target.serial == edit->serial &&
        !memcmp(&edit->previous, &target.file, sizeof(File)))
        return DN_OK;
    return status && status != DN_MISSING ? status : DN_STALE;
}

u16 fs_copy(const Edit *edit, u8 confirmed)
{
    if (edit->overwrite && !confirmed)
        return DN_CONFIRM;
    u16 status = check_edit(edit);
    if (status)
        return status;
    VolumeRequest item = {.bytes = edit->source.file.length, .flags = edit->overwrite ? V2_REPLACE : 0};
    text_copy(item.name, edit->target, NAME_CAP);
    status = request(edit->destination, V2_BEGIN, &item);
    if (!status) {
        job.source = edit->source;
        job.at = 0;
        job.crc = CRC_START;
        job.active = edit->destination + 1;
    }
    return status;
}

u8 fs_copying(void)
{
    return job.active != 0;
}

void fs_cancel(void)
{
    if (job.active) {
        volume_end(job.active - 1, V2_CANCEL);
        job.active = 0;
    }
}

u16 fs_step(void)
{
    if (!job.active)
        return DN_MISSING;
    u16 size = job.source.file.length;
    u16 status;
    if (job.at < size) {
        u16 left = size - job.at;
        u16 n = left < SECTOR_BYTES ? left : SECTOR_BYTES;
        status = fs_read(&job.source, job.at, &scratch, n);
        if (!status) {
            VolumeRequest data = {.buffer = &scratch, .count = n};
            job.crc = crc16(job.crc, &scratch, n);
            status = volume_on(job.active - 1, V2_WRITE, &data);
            job.at += n;
        }
        if (!status)
            return DN_OK;
    } else {
        status = job.crc != job.source.file.crc ? DN_CRC : volume_end(job.active - 1, V2_PUBLISH);
        if (!status) {
            job.active = 0;
            return DN_DONE;
        }
    }
    fs_cancel();
    return status;
}

u16 fs_edit(const Edit *edit, u8 remove, u8 confirmed)
{
    if (!confirmed)
        return DN_CONFIRM;
    u16 status = remove ? fs_check(&edit->source) : check_edit(edit);
    if (status)
        return status;
    VolumeRequest item = {.id = edit->source.file.id};
    text_copy(item.name, edit->target, NAME_CAP);
    return volume_on(edit->source.volume, remove ? V2_REMOVE : V2_RENAME, &item);
}

u16 fs_store(u16 parent, const char *name, const void *bytes, u16 size, u8 replace)
{
    if (size > SECTOR_BYTES)
        return DN_INVALID;
    VolumeRequest item = {.parent = parent, .bytes = size, .flags = replace ? V2_REPLACE : 0};
    text_copy(item.name, name, NAME_CAP);
    u16 status = request(PRIMARY, V2_BEGIN, &item);
    if (status)
        return status;
    if (size) {
        memcpy(&scratch, bytes, size);
        item.count = size;
        item.buffer = &scratch;
        status = volume_call(V2_WRITE, &item);
    }
    if (!status)
        status = volume_call(V2_PUBLISH, 0);
    if (status)
        volume_call(V2_CANCEL, 0);
    return status;
}

u16 fs_write_small(const char *name, const void *bytes, u16 size, u8 overwrite)
{
    return fs_store(0, name, bytes, size, overwrite);
}
