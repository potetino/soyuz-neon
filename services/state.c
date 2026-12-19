#include "runtime.h"
#include "learning.h"
#include "banks.h"
#include "volume2.h"

#define RECORD_MAGIC 0x4e44
#define SECTOR_PAYLOAD 500

typedef struct {
    u16 magic, type, version, generation, size;
    u8 payload[SECTOR_PAYLOAD];
    u16 crc;
} Record;

_Static_assert(sizeof(Record) == SECTOR_BYTES, "DN record sector");
_Static_assert(sizeof(Session) <= SECTOR_PAYLOAD, "DN session storage");
_Static_assert(WORK_STORE + sizeof(Record) <= WORK_DNAP, "State sector fits in WORK_BANK");

#define WORK_RECORD ((Record *)WORK_STORE)
static Store saved_session = {.base = 2, .magic = 0x4553};
Session session;

static u16 config(u16 *id)
{
    VolumeRequest item = {.parent = V2_SYSTEM};
    text_copy(item.name, "CONFIG", NAME_CAP);
    u16 status = volume_call(V2_FIND, &item);
    if (status == DN_NO_MEDIA && !fs_mount(PRIMARY))
        status = volume_call(V2_FIND, &item);
    if (!status && item.kind != V2_DIRECTORY)
        return DN_FORMAT;
    if (!status)
        *id = item.id;
    return status;
}

static void record_name(char *name, u16 slot)
{
    text_copy(name, "STATE0.BIN", NAME_CAP);
    name[5] += slot;
}

static u16 read_record(u16 folder, u16 slot)
{
    char name[NAME_CAP];
    FileRef file;
    record_name(name, slot);
    u16 status = fs_lookup_at(folder, name, &file);
    return status ? status : fs_load(&file, WORK_RECORD, sizeof(Record));
}

static u8 decode(const Record *r, const Store *s, void *out, u16 size)
{
    if (r->magic != RECORD_MAGIC || r->type != s->magic || r->version != 1 ||
        r->crc != crc16(CRC_START, r, offsetof(Record, crc))) return 0;
    if (s->magic == 0x424b && size == sizeof(Knowledge)) {
        const LegacyKnowledge *old = (const void *)r->payload;
        if (r->size == sizeof(*old) && old->version == 1) {
            know_upgrade(out, old);
            return 1;
        }
        if (r->size != size || ((const Knowledge *)(const void *)r->payload)->version != 2)
            return 0;
    } else if (r->size != size) return 0;
    memcpy(out, r->payload, size);
    return 1;
}

u16 store_load(Store *s, void *out, u16 size)
{
    if (size > SECTOR_PAYLOAD)
        return DN_INVALID;
    u16 folder;
    u16 status = config(&folder);
    if (status)
        return status;
    s->loaded = 0;
    u8 blank = 0;
    u16 previous = bank_window(WORK_BANK);
    for (u8 i = 0; i < 2; ++i) {
        status = read_record(folder, s->base + i);
        if (!status) {
            u16 age = WORK_RECORD->generation - s->generation;
            if ((!s->loaded || (age && age < 0x8000)) && decode(WORK_RECORD, s, out, size)) {
                s->generation = WORK_RECORD->generation;
                s->active = i;
                s->loaded = 1;
            }
        } else if (status == DN_MISSING) {
            ++blank;
        }
    }
    bank_restore(previous);
    if (s->loaded)
        return DN_OK;
    return blank == 2 ? DN_MISSING : DN_CRC;
}

u16 store_save(Store *s, const void *in, u16 size)
{
    if (size > SECTOR_PAYLOAD)
        return DN_INVALID;
    u16 folder;
    u16 status = config(&folder);
    if (status)
        return status;
    u16 previous = bank_window(WORK_BANK);
    Record *r = WORK_RECORD;
    memset(r, 0, sizeof(*r));
    r->magic = RECORD_MAGIC;
    r->type = s->magic;
    r->version = 1;
    r->generation = s->generation + 1;
    r->size = size;
    memcpy(r->payload, in, size);
    r->crc = crc16(CRC_START, r, offsetof(Record, crc));
    u8 slot = s->loaded ? s->active ^ 1 : 0;
    char name[NAME_CAP];
    record_name(name, s->base + slot);
    status = fs_store(folder, name, r, sizeof(*r), 1);
    if (!status) {
        s->active = slot;
        s->generation = r->generation;
        s->loaded = 1;
    }
    bank_restore(previous);
    return status;
}

u16 store_previous(const Store *s, void *out, u16 size)
{
    if (!s->loaded || size > SECTOR_PAYLOAD)
        return DN_MISSING;
    u16 folder;
    u16 status = config(&folder);
    if (status)
        return status;
    u16 previous = bank_window(WORK_BANK);
    Record *r = WORK_RECORD;
    status = read_record(folder, s->base + (s->active ^ 1));
    if (!status) {
        if (!decode(r, s, out, size))
            status = DN_MISSING;
    }
    bank_restore(previous);
    return status;
}

static u8 session_valid(void)
{
    if (session.volume >= VOLUME_COUNT || session.count > RESULT_LIMIT ||
        session.selected > session.count || session.history[HISTORY_CAP - 1] ||
        session.last_fact[sizeof(session.last_fact) - 1])
        return 0;
    for (u8 i = 0; i < session.count; ++i)
        if (session.results[i].volume >= VOLUME_COUNT ||
            !fs_name(session.results[i].file.name))
            return 0;
    return 1;
}

u16 session_load(void)
{
    u16 status = store_load(&saved_session, &session, sizeof(session));
    if (!status && !session_valid())
        status = DN_FORMAT;
    if (status)
        memset(&session, 0, sizeof(session));
    return status;
}

u16 session_save(void)
{
    if (safe_mode)
        return DN_READ_ONLY;
    return store_save(&saved_session, &session, sizeof(session));
}

u16 session_reset(void)
{
    Session blank;
    memset(&blank, 0, sizeof(blank));
    u16 status = store_save(&saved_session, &blank, sizeof(blank));
    if (!status)
        session = blank;
    return status;
}
