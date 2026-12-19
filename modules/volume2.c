#include "cf_index.h"
#include "volume2.h"
#include "file_panel.h"

#define SUPER_0 0x4e44
#define SUPER_1 0x3246
#define ENTRY_MAGIC 0x3245
#define RETIRED_DIRECTORY 3

/* Disk words are little-endian. Keep long quantities as explicit word pairs. */
typedef struct { u16 low, high; } Wide;
typedef struct {
    u16 magic[2], version, serial, generation, slots, used;
    Wide sectors;
    u16 crc;
} Super;
typedef struct {
    u16 magic, serial, id, generation, kind, parent;
    Wide start, bytes;
    char name[NAME_CAP];
    u16 data_crc, crc;
} Entry;
typedef struct {
    Entry a, b;
    u8 valid, selected;
} Pair;
typedef struct {
    Entry entry;
    u32 written;
    u16 old_generation;
    u8 active;
} Write;
typedef struct {
    Super super;
    u8 mounted, copy, degraded, can_write;
} Medium;

_Static_assert(sizeof(Super) == 20 && sizeof(Entry) == 38, "DNFS v2 wire layout");
_Static_assert(V2_BASE == DN_IDE_SECTORS, "Keep system sectors outside DNFS v2");

static Medium media[V2_DRIVES], *medium;
#define volume (medium->super)
#define mounted (medium->mounted)
#define super_copy (medium->copy)
#define degraded_super (medium->degraded)
static Write writer;
static Block disk;
static Slice extra[3];
static u32 origin;
static u8 hard;
static u8 device;
#define writable (medium->can_write)
static u32 cf_tail;
static u16 enumerated_parent;

static u32 wide(Wide w)
{
    return ((u32)w.high << 16) | w.low;
}

static Wide split(u32 n)
{
    return (Wide){(u16)n, (u16)(n >> 16)};
}

static u32 blocks(u32 bytes)
{
    return (bytes >> 9) + ((bytes & 511) != 0);
}

static u16 start_data(void)
{
    return 2 + 2 * volume.slots;
}

static u8 newer(u16 a, u16 b)
{
    return a != b && (u16)(a - b) < 0x8000;
}

static u16 read_sector(u32 block)
{
    return hard ? ide_read_lba(origin + block, &disk) :
                               fd_read_lba(device, (u16)block + 1, &disk);
}

static u16 read_super(u8 slot, Super *s)
{
    u16 status = read_sector(slot);
    if (status)
        return status;
    memcpy(s, &disk, sizeof(*s));
    if (s->magic[0] != SUPER_0 || s->magic[1] != SUPER_1 || s->version != 2)
        return DN_FORMAT;
    if (!s->serial || !s->slots || s->slots > V2_MAX_SLOTS || s->used > s->slots ||
        wide(s->sectors) <= (u16)(2 + 2 * s->slots) ||
        wide(s->sectors) > (hard ? V2_MAX_SECTORS - origin : FD1_SECTORS - 1))
        return DN_FORMAT;
    return crc16(CRC_START, s, offsetof(Super, crc)) == s->crc ? DN_OK : DN_CRC;
}

static u16 mount(VolumeRequest *r)
{
    if (writer.active == device + 1)
        return DN_BUSY;
    mounted = writable = 0;
    if (device == PRIMARY) {
        cf_tail = 0;
        enumerated_parent = 0;
        cf_reset();
    }
    if(device>=3){
        Slice slice={device,0};
        u16 rc=module_call(MOD_DISK_PART,PART_MOUNT,&slice);
        if(rc)return rc;
        extra[device-3]=slice;
        origin=slice.base;
    }
    Super first, second;
    u16 a = read_super(0, &first), b = read_super(1, &second);
    if (a && b)
        return a;
    if (!a && !b && (first.serial != second.serial || first.slots != second.slots ||
        wide(first.sectors) != wide(second.sectors) ||
        (first.generation == second.generation && first.used != second.used)))
        return DN_FORMAT;
    super_copy = a || (!b && newer(second.generation, first.generation));
    degraded_super = a || b;
    volume = super_copy ? second : first;
    if (hard) {
        if(device>=3 && wide(volume.sectors)!=extra[device-3].span)return DN_FORMAT;
        u16 low, high, features = 0;
        if (!disk_identify(&low, &high, &features)) {
            if (origin + wide(volume.sectors) > wide((Wide){low, high}))
                return DN_FORMAT;
            writable = (features & 0xd000) == ATA_FLUSH_VALID && !ide_sync();
        }
    }
    else writable = !degraded_super;
    mounted = 1;
    if (r)
        r->serial = volume.serial;
    return DN_OK;
}

static u16 same_medium(void)
{
    Super live, other;
    u16 status = read_super(super_copy, &live);
    if (!status && memcmp(&live, &volume, sizeof(live)))
        status = DN_STALE;
    if (!status) {
        u16 check = read_super(super_copy ^ 1, &other);
        if (check ? device != PRIMARY :
            (other.serial != volume.serial || newer(other.generation, volume.generation)))
            status = DN_STALE;
    }
    if (status) {
        mounted = writable = 0;
        writer.active = 0;
    }
    return status;
}

static u32 entry_lba(u16 id)
{
    return 2 * id;
}

static u16 entry_valid(const Entry *e, u16 id)
{
    if (e->magic != ENTRY_MAGIC || e->serial != volume.serial || e->id != id ||
        e->kind > RETIRED_DIRECTORY || e->parent > volume.used || e->parent == id ||
        crc16(CRC_START, e, offsetof(Entry, crc)) != e->crc)
        return DN_CRC;
    u32 count = blocks(wide(e->bytes)), first = wide(e->start);
    if (e->kind == V2_DIRECTORY || e->kind == V2_FILE) {
        if (!fs_name(e->name))
            return DN_FORMAT;
        if (e->kind == V2_FILE && count)
            return first >= start_data() && first < wide(volume.sectors) &&
                count <= wide(volume.sectors) - first ? DN_OK : DN_FORMAT;
    }
    return first || count ? DN_FORMAT : DN_OK;
}

static u16 get_pair(u16 id, Pair *p)
{
    if (!id || id > volume.used)
        return DN_MISSING;
    p->valid = 0;
    for (u8 i = 0; i < 2; ++i) {
        u16 status = read_sector((u16)(2 * id + i));
        if (status)
            return status;
        Entry *e = i ? &p->b : &p->a;
        memcpy(e, &disk, sizeof(*e));
        if (!entry_valid(e, id))
            p->valid |= 1 << i;
    }
    if (!p->valid)
        return DN_CRC;
    if (p->valid == 3 && p->a.generation == p->b.generation &&
        memcmp(&p->a, &p->b, sizeof(Entry)))
        return DN_FORMAT;
    p->selected = p->valid == 2 || (p->valid == 3 && newer(p->b.generation, p->a.generation));
    if (device == PRIMARY) {
        const Entry *entry = p->selected ? &p->b : &p->a;
        cf_remember(id,entry->kind==V2_DELETED ? CF_DELETED :
                    entry->kind==RETIRED_DIRECTORY ? CF_UNKNOWN : entry->parent,entry->name);
    }
    return DN_OK;
}

static Entry *selected(Pair *p)
{
    return p->selected ? &p->b : &p->a;
}

static u8 live(const Entry *e)
{
    return e->kind == V2_FILE || e->kind == V2_DIRECTORY;
}

static u16 directory(u16 id)
{
    if (!id)
        return DN_OK;
    Pair p;
    u16 status = get_pair(id, &p);
    return status ? status : selected(&p)->kind == V2_DIRECTORY ? DN_OK : DN_MISSING;
}

static u16 find(u16 parent, const char *name, u16 after, Entry *out, u16 *vacant)
{
    /* Reuse only read-only sequential CF enumeration, never a write check. */
    u8 enumerate = device == PRIMARY && !name && !vacant;
    u16 status = DN_OK;
    if (!enumerate || parent != enumerated_parent) {
        status = directory(parent);
        if (status)
            return status;
        if (enumerate)
            enumerated_parent = parent;
    }
    for (u16 id = after + 1; id <= volume.used; ++id) {
        if (device == PRIMARY) {
            id=cf_candidate(id,volume.used,parent,name,vacant);
            if (id>volume.used) break;
        }
        Pair p;
        status = get_pair(id, &p);
        if (status)
            return status;
        const Entry *e = selected(&p);
        if (e->kind == V2_DELETED && vacant && !*vacant)
            *vacant = id;
        if (live(e) && e->parent == parent && (!name || text_equal(name, e->name))) {
            *out = *e;
            return DN_OK;
        }
    }
    return DN_MISSING;
}

static void result(VolumeRequest *r, const Entry *e)
{
    r->id = e->id;
    r->parent = e->parent;
    r->kind = e->kind;
    r->bytes = wide(e->bytes);
    r->crc = e->data_crc;
    r->serial = e->serial;
    text_copy(r->name, e->name, sizeof(r->name));
}

static u16 input_ok(const VolumeRequest *r)
{
    return r->buffer && (u16)r->buffer < APERTURE && r->count <= SECTOR_BYTES &&
        r->count <= APERTURE - (u16)r->buffer;
}

static u16 read_file(VolumeRequest *r, const Entry *e)
{
    u32 size = wide(e->bytes);
    if (e->kind != V2_FILE || r->offset > size || !input_ok(r))
        return DN_INVALID;
    if (r->count > size - r->offset)
        r->count = (u16)(size - r->offset);
    r->serial = e->serial;
    u16 remaining = r->count;
    u8 *out = r->buffer;
    u32 pos = r->offset;
    while (remaining) {
        u16 in = (u16)pos & 511;
        u16 n = SECTOR_BYTES - in;
        if (n > remaining)
            n = remaining;
        u16 status = read_sector(wide(e->start) + (pos >> 9));
        if (status)
            return status;
        memcpy(out, disk.bytes + in, n);
        out += n;
        pos += n;
        remaining -= n;
    }
    return DN_OK;
}

static u16 extent(u32 need, u32 *out)
{
    if (!need) {
        *out = 0;
        return DN_OK;
    }
    u32 first = start_data(), limit = wide(volume.sectors);
    /* The mounted primary has one writer. Above the high-water mark of
       BOTH directory copies no extents can be live. Reserve even aborted
       writes until remount. Fall back to first fit at end of media. */
    if (device==PRIMARY && cf_tail && need<=limit-cf_tail) {
        *out=cf_tail; cf_tail+=need;
        return DN_OK;
    }
    while (first < limit && need <= limit - first) {
        u32 next = first, high = first;
        for (u16 id = 1; id <= volume.used; ++id) {
            Pair p;
            u16 status = get_pair(id, &p);
            if (status)
                return status;
            for (u8 i = 0; i < 2; ++i) {
                const Entry *e = i ? &p.b : &p.a;
                if (!(p.valid & (1 << i)) || e->kind != V2_FILE || !wide(e->bytes))
                    continue;
                u32 a = wide(e->start), end = a + blocks(wide(e->bytes));
                if (end>high) high=end;
                if (a < next + need && end > next)
                    next = end;
            }
        }
        if (device==PRIMARY && high<=limit && need<=limit-high) {
            *out=high; cf_tail=high+need;
            return DN_OK;
        }
        if (next == first) {
            *out = first;
            return DN_OK;
        }
        first = next;
    }
    return DN_FULL;
}

static u16 information(VolumeRequest *r, Item *items, u8 step)
{
    /* A root panel needs the same records as the space accounting pass. */
    u16 listed = 0, vacant = volume.slots - volume.used;
    /* The disk utility polls input between pairs. Keep both generations
       in the count exactly as for the synchronous V2_INFO. */
    u16 cursor = step ? r->id : 0;
    u32 used = cursor ? wide(volume.sectors) - r->offset : start_data();
    for (u16 id = cursor + 1; id <= volume.used; ++id) {
        Pair p;
        u16 status = get_pair(id, &p);
        if (status)
            return status;
        const Entry *e = selected(&p);
        if (e->kind == V2_DELETED) ++vacant;
        if (items && listed <= PAGE_ROWS && live(e) && !e->parent) {
            Item *item = &items[listed++];
            item->id = id;
            item->bytes = wide(e->bytes);
            item->kind = e->kind;
            text_copy(item->name, e->name, NAME_CAP);
        }
        if ((p.valid & 1) && p.a.kind == V2_FILE)
            used += blocks(wide(p.a.bytes));
        if ((p.valid & 2) && p.b.kind == V2_FILE &&
            (!(p.valid & 1) || wide(p.b.start) != wide(p.a.start)))
            used += blocks(wide(p.b.bytes));
        if (used >= wide(volume.sectors)) {
            used = wide(volume.sectors);
            /* Continue counting reusable slots even on a full volume. */
        }
        if (step) {
            r->id = id;
            break;
        }
    }
    r->bytes = wide(volume.sectors);
    r->offset = used > r->bytes ? 0 : r->bytes - used;
    r->flags = writable && !safe_mode;
    r->count = items ? listed : volume.used;
    r->parent = vacant; /* V2_INFO: free name slots including tombstones. */
    r->kind = degraded_super;
    r->serial = volume.serial;
    return DN_OK;
}

static u16 write_sector(u32 lba)
{
    if (lba >= wide(volume.sectors)) return DN_INVALID;
    u16 status;
    Block verify;
    if (hard) {
        status = ide_write_data(origin + lba, &disk);
        if (!status) status = ide_read_lba(origin + lba, &verify);
    } else {
        /* LBA 0 is the bootstrap, outside both DNFS superblocks. */
        u16 sector = (u16)lba + 1;
        status = fd_sector(device, sector, &disk, 1);
        if (!status) status = fd_sector(device, sector, &verify, 0);
    }
    if (!status && memcmp(&disk, &verify, SECTOR_BYTES))
        status = DN_CRC;
    return status;
}

static u16 publish_record(u32 lba, const void *record, u16 size)
{
    memset(&disk, 0, sizeof(disk));
    memcpy(&disk, record, size);
    u16 status = write_sector(lba);
    if (!status && hard)
        status = ide_sync();
    if (status)
        writable = 0;
    return status;
}

static u16 publish(Entry *e, u16 old_generation)
{
    u16 status = same_medium();
    if (status)
        return status;
    u8 slot = 0;
    if (e->id <= volume.used) {
        Pair p;
        status = get_pair(e->id, &p);
        if (status)
            return status;
        if (selected(&p)->generation != old_generation)
            return DN_STALE;
        slot = p.selected ^ 1;
    }
    e->generation = old_generation + 1;
    e->crc = crc16(CRC_START, e, offsetof(Entry, crc));
    enumerated_parent = 0;
    if (device == PRIMARY) cf_remember(e->id,CF_UNKNOWN,0);
    status = publish_record(entry_lba(e->id) + slot, e, sizeof(*e));
    if (!status && e->id > volume.used) {
        status = publish_record(entry_lba(e->id) + 1, e, sizeof(*e));
        if (!status) {
            Super updated = volume;
            updated.used = e->id;
            ++updated.generation;
            updated.crc = crc16(CRC_START, &updated, offsetof(Super, crc));
            status = publish_record((super_copy ^ 1), &updated, sizeof(updated));
            if (!status) {
                volume = updated;
                super_copy ^= 1;
            }
        }
    }
    return status;
}

static u16 prepare(const VolumeRequest *r, u16 kind, Entry *e, u16 *generation)
{
    if (!fs_name(r->name))
        return DN_INVALID;
    if (device == PRIMARY && r->parent == V2_CORE)
        return DN_DENIED;
    u16 vacant = 0;
    u16 status = find(r->parent, r->name, 0, e, &vacant);
    u16 id;
    if (!status) {
        if (kind != V2_FILE || e->kind != V2_FILE || !(r->flags & V2_REPLACE))
            return DN_EXISTS;
        id = e->id;
        *generation = e->generation;
    } else if (status == DN_MISSING) {
        status = directory(r->parent);
        if (status)
            return status;
        if (!vacant && volume.used == volume.slots)
            return DN_FULL;
        id = vacant ? vacant : volume.used + 1;
        *generation = 0;
        if (vacant) {
            Pair p;
            status = get_pair(id, &p);
            if (status)
                return status;
            *generation = selected(&p)->generation;
        }
    } else {
        return status;
    }
    memset(e, 0, sizeof(*e));
    e->magic = ENTRY_MAGIC;
    e->serial = volume.serial;
    e->id = id;
    e->kind = kind;
    e->parent = r->parent;
    e->data_crc = CRC_START;
    text_copy(e->name, r->name, sizeof(e->name));
    return DN_OK;
}

static u16 begin(VolumeRequest *r)
{
    u16 status = prepare(r, V2_FILE, &writer.entry, &writer.old_generation);
    if (status)
        return status;
    u32 start;
    status = extent(blocks(r->bytes), &start);
    if (!status) {
        writer.entry.start = split(start);
        writer.entry.bytes = split(r->bytes);
        writer.written = 0;
        writer.active = device + 1;
    }
    return status;
}

static u16 write_file(const VolumeRequest *r)
{
    if (!writer.active)
        return DN_MISSING;
    u32 left = wide(writer.entry.bytes) - writer.written;
    if (!left || !input_ok(r) || r->count != (left < SECTOR_BYTES ? (u16)left : SECTOR_BYTES))
        return DN_INVALID;
    u16 status = same_medium();
    if (!status) {
        memset(&disk, 0, sizeof(disk));
        memcpy(disk.bytes, r->buffer, r->count);
        status = write_sector(wide(writer.entry.start) + (writer.written >> 9));
    }
    if (status) {
        writer.active = 0;
        return status;
    }
    writer.entry.data_crc = crc16(writer.entry.data_crc, r->buffer, r->count);
    writer.written += r->count;
    return DN_OK;
}

static u16 edit(u16 op, const VolumeRequest *r, Entry *e)
{
    if (device == PRIMARY && (e->id <= V2_CORE || e->parent == V2_CORE ||
        (op == V2_MOVE && r->parent == V2_CORE)))
        return DN_DENIED;
    Entry other;
    u16 status;
    if (op == V2_RENAME || op == V2_MOVE) {
        const char *name = op == V2_MOVE ? e->name : r->name;
        u16 parent = op == V2_MOVE ? r->parent : e->parent;
        if (!fs_name(name))
            return DN_INVALID;
        status = find(parent, name, 0, &other, 0);
        if (!status)
            return other.id == e->id ? DN_OK : DN_EXISTS;
        if (status != DN_MISSING)
            return status;
        if (op == V2_MOVE) {
            for (u16 id = parent, depth = 0; id;) {
                if (id == e->id)
                    return DN_DENIED;
                if (++depth > volume.used)
                    return DN_FORMAT;
                Pair ancestor;
                status = get_pair(id, &ancestor);
                if (status)
                    return status;
                const Entry *node = selected(&ancestor);
                if (node->kind != V2_DIRECTORY)
                    return DN_MISSING;
                id = node->parent;
            }
            e->parent = parent;
        } else {
            text_copy(e->name, name, sizeof(e->name));
        }
    } else {
        if (e->kind == V2_DIRECTORY) {
            status = find(e->id, 0, 0, &other, 0);
            if (status != DN_MISSING)
                return status ? status : DN_DENIED;
            e->kind = RETIRED_DIRECTORY;
        } else {
            e->kind = V2_DELETED;
        }
        e->start = e->bytes = (Wide){0, 0};
        e->name[0] = 0;
    }
    return publish(e, e->generation);
}

u16 module_main(u16 op, void *args)
{
    VolumeRequest *r = args;
    if (r && (u16)r > APERTURE - sizeof(*r))
        return DN_INVALID;
    device = r ? r->device : PRIMARY;
    if (device >= V2_DRIVES)
        return DN_INVALID;
    hard=!device||device>=3;
    origin=device>=3?extra[device-3].base:V2_BASE;
    medium = &media[device];
    if (op == V2_MOUNT)
        return mount(r);
    if (writer.active && op >= V2_BEGIN && op <= V2_CANCEL && writer.active != device + 1)
        return DN_BUSY;
    if (op == V2_CANCEL) {
        writer.active = 0;
        return DN_OK;
    }
    if (op != V2_PUBLISH && !r)
        return DN_INVALID;
    if (!mounted)
        return DN_NO_MEDIA;
    if (op == V2_ACCESS)
        return writable && !safe_mode ? DN_OK : DN_READ_ONLY;
    if (op >= V2_MKDIR && op <= V2_MOVE && (!writable || safe_mode))
        return DN_READ_ONLY;
    if (writer.active && op >= V2_MKDIR && op <= V2_MOVE && op != V2_WRITE && op != V2_PUBLISH)
        return DN_BUSY;
    Entry e;
    u16 status;
    switch (op) {
    case V2_INFO:
        return information(r, 0, 0);
    case V2_SPACE_STEP:
        if (!disk_active || r->id > volume.used) return DN_INVALID;
        return information(r, 0, 1);
    case V2_PANEL:
        if (r->count != sizeof(Item) * (PAGE_ROWS + 1) || !input_ok(r))
            return DN_INVALID;
        return information(r, r->buffer, 0);
    case V2_SCAN:
        if (r->id > volume.used)
            return DN_INVALID;
        while (r->id < volume.used) {
            Pair p;
            status = get_pair(++r->id, &p);
            if (status)
                return status;
            if (live(selected(&p))) {
                result(r, selected(&p));
                r->flags = p.valid;
                return DN_OK;
            }
            keyboard_sample();
        }
        return DN_MISSING;
    case V2_FIND:
    case V2_NEXT:
        if (op == V2_NEXT && r->id > volume.used)
            return DN_INVALID;
        status = find(r->parent, op == V2_FIND ? r->name : 0, op == V2_NEXT ? r->id : 0, &e, 0);
        if (!status)
            result(r, &e);
        return status;
    case V2_MKDIR: {
        u16 generation;
        status = prepare(r, V2_DIRECTORY, &e, &generation);
        if (!status)
            status = publish(&e, generation);
        if (!status)
            result(r, &e);
        return status;
    }
    case V2_BEGIN:
        return begin(r);
    case V2_WRITE:
        return write_file(r);
    case V2_PUBLISH:
        if (!writer.active || writer.written != wide(writer.entry.bytes))
            return DN_INVALID;
        writer.active = 0;
        status = hard ? ide_sync() : DN_OK;
        if (!status)
            status = publish(&writer.entry, writer.old_generation);
        if (status)
            writable = 0;
        return status;
    case V2_LOCATE: case V2_GET: case V2_EXTENT: case V2_READ: case V2_RENAME: case V2_REMOVE: case V2_MOVE: {
        Pair p;
        status = get_pair(r->id, &p);
        if (status)
            return status;
        e = *selected(&p);
        if (!live(&e))
            return DN_MISSING;
        if (op == V2_LOCATE || op == V2_GET) {
            if (op == V2_LOCATE) r->offset = wide(e.start);
            result(r, &e);
            return DN_OK;
        }
        if (op == V2_EXTENT) {
            if (e.kind != V2_FILE || (e.bytes.low & (SECTOR_BYTES - 1)) ||
                e.bytes.high >= SECTOR_BYTES)
                return DN_FORMAT;
            r->count = (e.bytes.high << 7) | (e.bytes.low >> 9);
            if (!r->count)
                return DN_FORMAT;
            result(r, &e);
            r->offset = (hard ? origin : 1) + wide(e.start);
            return DN_OK;
        }
        if (op == V2_READ)
            return read_file(r, &e);
        return edit(op, r, &e);
    }
    default:
        return DN_UNSUPPORTED;
    }
}
