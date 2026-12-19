#include "abi.h"
#include "banks.h"
#include "module.h"
#include "native.h"

#define HANDLES 4

typedef struct {
    FileRef file;
    u8 active;
} OpenFile;

Mailbox abi_mailbox;
static OpenFile handles[HANDLES];
static Edit staged;
static u8 staged_op;

static u16 open_handle(Mailbox *box)
{
    u16 status = fs_check(&box->ref);
    if (status)
        return status;
    for (u16 i = 0; i < HANDLES; ++i) {
        if (!handles[i].active) {
            handles[i].file = box->ref;
            handles[i].active = 1;
            box->value = i;
            return DN_OK;
        }
    }
    return DN_BUSY;
}

static u16 edit_request(u16 op, Mailbox *box)
{
    if (box->flags == CALL_PREPARE) {
        staged_op = 0;
        u16 status = fs_prepare(&staged, &box->ref, box->name, box->volume);
        if (status)
            return status;
        staged_op = op;
        box->value = staged.overwrite;
        return DN_OK;
    }
    if (staged_op != op)
        return DN_STALE;
    staged_op = 0;
    if (staged.source.volume != PRIMARY) {
        u16 status = fs_mount(staged.source.volume);
        if (status)
            return status;
    }
    u8 approved = box->flags == CALL_APPROVED;
    return op == COPY ? fs_copy(&staged, approved) : fs_edit(&staged, op == DELETE, approved);
}

void service_abort(void)
{
    staged_op = 0;
    fs_cancel();
    app_cancel();
    if (native_tasks)
        module_call(MOD_NATIVE, NATIVE_CANCEL, 0);
}

static u16 dispatch(u16 op)
{
    Mailbox *box = &abi_mailbox;
    switch (op) {
    case SYSINFO:
        box->info[0] = DN_RELEASE_CODE;
        box->info[1] = safe_mode;
        box->info[2] = DN_ABI_MAJOR;
        box->info[3] = DN_ABI_MINOR;
        return DN_OK;
    case MEMINFO:
        box->info[0] = ram_banks;
        box->info[1] = STACK_TOP - STACK_FLOOR;
        box->info[2] = arena_pages - system_pages;
        box->info[3] = bank_available();
        return DN_OK;
    case DEVLIST:
    case VOLLIST:
        box->info[0] = fs_health(PRIMARY);
        box->info[1] = fs_health(FD0_VOLUME);
        box->info[3] = fs_health(FD1_VOLUME);
        box->info[2] = fs_free();
        return DN_OK;
    case FILELIST:
        if (box->volume >= VOLUME_COUNT || box->slot >= CATALOG_COUNT)
            return DN_INVALID;
        return fs_reference(box->volume, box->slot, &box->ref);
    case FILESTAT:
        if (box->volume >= VOLUME_COUNT)
            return DN_INVALID;
        return fs_lookup(box->volume, box->name, &box->ref);
    case OPEN:
        return open_handle(box);
    case READ:
        if (box->slot >= HANDLES || !handles[box->slot].active || box->length > SECTOR_BYTES)
            return DN_INVALID;
        return fs_read(&handles[box->slot].file, box->offset, box->buffer.bytes, box->length);
    case CLOSE:
        if (box->slot >= HANDLES || !handles[box->slot].active)
            return DN_INVALID;
        handles[box->slot].active = 0;
        return DN_OK;
    case WRITE:
        if (box->volume != PRIMARY)
            return DN_READ_ONLY;
        if (box->length > SECTOR_BYTES)
            return DN_INVALID;
        return fs_write_small(box->name, box->buffer.bytes, box->length,
                              box->flags == CALL_APPROVED);
    case COPY:
    case RENAME:
    case DELETE:
        return edit_request(op, box);
    case EXEC:
        return app_start(&box->ref);
    case TASKLIST:
        box->info[0] = 2 + fs_copying() + app_active() + native_tasks;
        box->info[1] = fs_copying();
        box->info[2] = app_active();
        box->info[3] = native_tasks;
        return DN_OK;
    case WAIT:
        return (fs_copying() || app_active() || native_tasks) ? DN_BUSY : DN_DONE;
    case CANCEL:
        service_abort();
        return DN_CANCELLED;
    case CLOCK:
        box->info[0] = rtc_now >> 16;
        box->info[1] = (u8)(rtc_now >> 8);
        box->info[2] = (u8)rtc_now;
        box->info[3] = clock_elapsed;
        return DN_OK;
    default:
        return DN_UNSUPPORTED;
    }
}

u16 service(u16 op)
{
    static const char *const labels[] = {
        [SYSINFO] = "СИСТЕМА", [MEMINFO] = "ПАМЯТЬ", [DEVLIST] = "ПЛАТЫ",
        [FILESTAT] = "ФАЙЛ", [READ] = "ЧТЕНИЕ", [WRITE] = "ЗАПИСЬ",
        [COPY] = "КОПИЯ", [RENAME] = "ИМЯ", [DELETE] = "УДАЛ.",
        [TASKLIST] = "ЗАДАЧИ", [EXEC] = "ПУСК", [CANCEL] = "ОТМЕНА", [CLOCK] = "ЧАСЫ"
    };
    u16 status = dispatch(op);
    if (op >= sizeof(labels) / sizeof(labels[0]) || !labels[op])
        return status;
    if (op >= COPY && op <= DELETE && abi_mailbox.flags == CALL_PREPARE)
        return status;
    const char *name = 0;
    if (op == FILESTAT || op == WRITE || (op >= COPY && op <= DELETE))
        name = abi_mailbox.name;
    else if (op == EXEC)
        name = abi_mailbox.ref.file.name;
    else if (op == READ && abi_mailbox.slot < HANDLES && handles[abi_mailbox.slot].active)
        name = handles[abi_mailbox.slot].file.file.name;
    ui_operation(labels[op], name, op == COPY && !status ? DN_BUSY : status);
    return status;
}

u16 dn_trap(u16 op, const Mailbox *mailbox, u16 size)
{
    if (mailbox != &abi_mailbox || size != sizeof(*mailbox))
        return DN_INVALID;
    /* Mutations are granted by the local planner, outside the public TRAP path. */
    if (op == WRITE || op == COPY || op == RENAME || op == DELETE)
        return DN_DENIED;
    return service(op);
}
