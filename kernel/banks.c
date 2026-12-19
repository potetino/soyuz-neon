#include "banks.h"
#include "core.h"
#include "status.h"


#define leases ((Lease *)APERTURE)
_Static_assert(LEASE_COUNT * sizeof(Lease) <= WORK_EDITOR - APERTURE, "Bank table");

u16 system_pages;
static u16 available;
/* Keep the first unused tail out of hot first-fit scans. */
static u16 limit;
_Static_assert(LEASE_COUNT * sizeof(Lease) + 128 <= WORK_EDITOR - APERTURE, "Work reserve");

void banks_init(void)
{
    limit = 0;
    system_pages = ARENA_PAGES;
    if (video_bank == arena_bank + ARENA_VIDEO_FALLBACK)
        system_pages += VIDEO_PAGES;
    available = arena_pages - system_pages;
    u16 previous = bank_window(WORK_BANK);
    memset(leases, 0, LEASE_COUNT * sizeof(Lease));
    bank_restore(previous);
}

u16 bank_available(void)
{
    return available;
}

/* The caller must have selected WORK_BANK. */
static Lease *find_lease(u16 owner, const BankRef *ref)
{
    if (ref->slot >= limit)
        return 0;
    Lease *lease = &leases[ref->slot];
    return lease->pages && lease->serial == ref->serial && lease->owner == owner ? lease : 0;
}

void bank_snapshot(Lease *out)
{
    u16 previous=bank_window(WORK_BANK);
    memcpy(out,leases,LEASE_COUNT*sizeof(Lease));
    bank_restore(previous);
}

static u16 find_space(u16 pages)
{
    u16 first = system_pages;
    while (first + pages <= arena_pages) {
        u16 i;
        for (i = 0; i < limit; ++i) {
            const Lease *lease = &leases[i];
            u16 end = lease->first + lease->pages;
            if (lease->pages && first < end && lease->first < first + pages) {
                first = end;
                break;
            }
        }
        if (i == limit)
            return first;
    }
    return 0;
}

u16 bank_claim(u16 owner, u16 pages, BankRef *out)
{
    if (!owner || !pages)
        return DN_INVALID;
    if (pages > available)
        return DN_FULL;
    u16 previous = bank_window(WORK_BANK);
    u16 status = DN_FULL;
    u16 first = find_space(pages);
    if (first) {
        for (u16 i = 0; i < LEASE_COUNT; ++i) {
            Lease *lease = &leases[i];
            if (lease->pages || lease->serial == 0xffff)
                continue;
            lease->owner = owner;
            lease->first = first;
            lease->pages = pages;
            out->serial = ++lease->serial;
            out->slot = i;
            if (i >= limit) limit = i + 1;
            available -= pages;
            status = DN_OK;
            break;
        }
    }
    bank_restore(previous);
    return status;
}

u16 bank_release(u16 owner, const BankRef *ref)
{
    u16 previous = bank_window(WORK_BANK);
    Lease *lease = find_lease(owner, ref);
    if (lease) {
        available += lease->pages;
        lease->pages = 0;
        while (limit && !leases[limit - 1].pages) --limit;
    }
    bank_restore(previous);
    return lease ? DN_OK : DN_INVALID;
}

static u16 physical(u16 index)
{
    return arena_bank + index * WINDOW_STEP;
}

u16 bank_map(u16 owner, const BankRef *ref, u16 page, u16 *previous)
{
    u16 saved = bank_window(WORK_BANK);
    const Lease *lease = find_lease(owner, ref);
    if (!lease || page >= lease->pages) {
        bank_restore(saved);
        return DN_INVALID;
    }
    u16 target = physical(lease->first + page);
    *previous = saved;
    bank_select(target);
    return DN_OK;
}

u16 bank_base(u16 owner, const BankRef *ref)
{
    u16 previous;
    if (bank_map(owner, ref, 0, &previous))
        return 0;
    u16 base = MMIO16(UR6);
    bank_restore(previous);
    return base;
}

/* Translate a logical range into an offset from the start of the arena. */
static u16 locate(u16 owner, const BankRef *ref, u32 *offset, u16 bytes)
{
    const Lease *lease = find_lease(owner, ref);
    if (!lease)
        return DN_INVALID;
    u32 size = (u32)lease->pages << 13;
    if (*offset > size || bytes > size - *offset)
        return DN_INVALID;
    *offset += (u32)lease->first << 13;
    return DN_OK;
}

static void transfer(u32 offset, void *buf, u16 bytes, u8 write)
{
    u8 *p = buf;
    while (bytes) {
        u16 in_page = (u16)offset & (BANK_BYTES - 1);
        u16 n = BANK_BYTES - in_page;
        if (n > bytes)
            n = bytes;
        bank_select(physical((u16)(offset >> 13)));
        void *window = (void *)(APERTURE + in_page);
        if (write)
            memcpy(window, p, n);
        else
            memcpy(p, window, n);
        offset += n;
        p += n;
        bytes -= n;
    }
}

static u16 access(u16 owner, const BankRef *ref, u32 offset, void *buf, u16 bytes, u8 write)
{
    u16 previous = bank_window(WORK_BANK);
    u16 status = locate(owner, ref, &offset, bytes);
    if (!status)
        transfer(offset, buf, bytes, write);
    bank_restore(previous);
    return status;
}

u16 bank_read(u16 owner, const BankRef *ref, u32 offset, void *out, u16 bytes)
{
    return access(owner, ref, offset, out, bytes, 0);
}

u16 bank_write(u16 owner, const BankRef *ref, u32 offset, const void *in, u16 bytes)
{
    return access(owner, ref, offset, (void *)in, bytes, 1);
}

u16 bank_copy(u16 owner, const BankRef *dst, u32 to,
              const BankRef *src, u32 from, u16 bytes)
{
    u16 previous = bank_window(WORK_BANK);
    u16 status = locate(owner, dst, &to, bytes);
    if (!status)
        status = locate(owner, src, &from, bytes);
    if (!status && to != from) {
        u8 scratch[64];
        u8 backwards = to > from && to - from < bytes;
        while (bytes) {
            u16 n = bytes < sizeof(scratch) ? bytes : sizeof(scratch);
            bytes -= n;
            u16 at = backwards ? bytes : 0;
            transfer(from + at, scratch, n, 0);
            transfer(to + at, scratch, n, 1);
            if (!backwards) {
                from += n;
                to += n;
            }
        }
    }
    bank_restore(previous);
    return status;
}

#include "cf_index.h"
/* Two-byte tags in the free tail of the system work bank. Skip definite
   non-matches only. Every positive still checks both directory records
   and their CRC/generation. Hash the name BEFORE mapping UR6: the name
   may belong to the caller in MOD_VOLUME. */
#define tags ((u16 *)WORK_CF_TAGS)
#define tag_count ((BANK_BYTES - (WORK_CF_TAGS-APERTURE))/2)
_Static_assert(tag_count == 1792, "CF index must fit after knowledge draft");
static u16 cf_tag(u16 parent,const char *name)
{
    if (parent>=255) return parent==CF_DELETED ? CF_DELETED : CF_UNKNOWN;
    return (parent<<8) | (name ? (u8)crc16(0xffff,name,text_length(name)) : 0);
}

void cf_reset(void)
{
    u16 old=bank_window(WORK_BANK);
    memset(tags,0xff,tag_count*2);
    bank_restore(old);
}

void cf_remember(u16 id,u16 parent,const char *name)
{
    if (id>tag_count) return;
    u16 tag=cf_tag(parent,name);
    u16 old=bank_window(WORK_BANK);
    tags[id-1]=tag;
    bank_restore(old);
}

u16 cf_candidate(u16 id,u16 last,u16 parent,const char *name,u16 *vacant)
{
    u16 query=cf_tag(parent,name);
    u16 mask=name?0xffff:0xff00;
    if (last>tag_count) last=tag_count;
    u16 old=bank_window(WORK_BANK);
    const u16 *table=tags;
    u16 first=0;
    for (;id<=last;++id) {
        u16 t=table[id-1];
        if (t==CF_UNKNOWN || (t&mask)==query) break;
        if (t==CF_DELETED && !first) first=id;
    }
    bank_restore(old);
    if (first && vacant && !*vacant) *vacant=first;
    return id;
}

/* Called synchronously by the diagnostic overlay. No scheduling, allocation
   or callbacks between checking the leases and restoring UR6. The result
   must live on the resident stack, never in the mapped module. */
u16 bank_test_free(u16 page, u16 pass, RamFault *fault)
{
    if (page < system_pages || page >= arena_pages || pass >= 4)
        return DN_INVALID;
    u16 previous = bank_window(WORK_BANK);
    for (u16 i=0; i<limit; ++i) {
        const Lease *l=&leases[i];
        if (l->pages && page>=l->first && page-l->first<l->pages) {
            bank_restore(previous);
            return DN_MISSING;
        }
    }
    bank_select(physical(page));
    volatile u16 *mem=(volatile u16 *)APERTURE;
    u16 seed=pass<2 ? 0x5555 : (0x35a7 ^ page);
    if (pass&1) seed=~seed;
    u16 mask=pass<2 ? 0 : 0xffff;
    for (u16 i=0; i<BANK_BYTES/2; ++i)
        mem[i]=seed ^ (i & mask);
    for (u16 i=0; i<BANK_BYTES/2; ++i) {
        u16 want=seed ^ (i & mask), got=mem[i];
        if (got!=want) {
            bank_restore(previous);
            fault->offset=i*2;
            fault->expected=want;
            fault->actual=got;
            return DN_IO;
        }
    }
    bank_restore(previous);
    return DN_OK;
}
