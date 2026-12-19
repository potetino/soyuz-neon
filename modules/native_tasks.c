#include "abi.h"
#include "native.h"
#include "desk.h"
#include "sdk_io.h"
#include "display.h"
#include "tools_ui.h"
#include "window.h"
#include "mouse.h"
#include "panel.h"
#include "alarm.h"
#include "system_tools.h"

#define TASKS NATIVE_TASK_LIMIT

typedef struct {
    NativeContext context;
    BankRef bank;
    char name[NAME_CAP];
    u16 text_end, data_end, floor, wake, rights;
    u8 live, asleep, stopping, volume, capture, stream_start;
} Task;

static Task tasks[TASKS];
static u8 next_task;
static u16 gallery_owner, screen_owner;
static u8 file_users,store_users,hidden;
static u8 mouse_pace, mouse_buttons;
static Block package_block;

static u16 check(const NativeHeader *h, u16 length)
{
    if (h->magic[0] != 0x4e44 || h->magic[1] != 0x5845 || h->format != NATIVE_FORMAT)
        return DN_FORMAT;
    if (h->abi != NATIVE_ABI || h->banks != 1 || (h->rights & ~NATIVE_RIGHTS))
        return DN_UNSUPPORTED;
    u32 loaded = (u32)NATIVE_HEADER + h->text + h->data;
    if ((h->reserved && !(h->rights & NATIVE_STREAM)) ||
        (h->entry & 1) || (h->text & 1) || h->entry >= h->text ||
        (h->stack & 1) || h->stack < NATIVE_STACK_MIN || h->stack > NATIVE_STACK_MAX ||
        loaded != length || loaded + h->bss + h->stack > BANK_BYTES)
        return DN_FORMAT;
    return DN_OK;
}

static u8 free_task(void)
{
    u8 i;
    if (CONTEXT_COUNT>=(int)TASKS) return TASKS;
    for (i = 0; i < TASKS && tasks[i].live; ++i) { }
    return i;
}

static void activate(u8 i, const NativeHeader *h, const BankRef *bank, const char *name,
                     u8 volume, u32 payload, u16 sectors)
{
    Task *task = &tasks[i];
    memset(task, 0, sizeof(*task));
    task->bank = *bank;
    task->context.pc = NATIVE_TEXT + h->entry;
    task->context.sp = NATIVE_TOP;
    task->context.psw = 0340;
    if (h->rights & NATIVE_STREAM) {
        task->stream_start = ram_banks <= 2048 / 8;
        task->context.r[0] = volume;
        task->context.r[1] = (u16)payload;
        task->context.r[2] = (u16)(payload >> 16);
        task->context.r[3] = sectors;
    }
    task->text_end = NATIVE_TEXT + h->text;
    task->data_end = task->text_end + h->data;
    task->data_end += h->bss;
    task->floor = NATIVE_TOP - h->stack;
    task->rights = h->rights;
    task->volume = volume;
    task->capture = NATIVE_MANUAL;
    text_copy(task->name, name, sizeof(task->name));
    task->live = 1;
    ++native_tasks;
    ui_text("Нативное приложение ");
    ui_line(task->name);
}

static u16 start(const FileRef *file)
{
    if (safe_mode || file->file.type != FT_APP)
        return DN_DENIED;
    u8 i = free_task();
    if (i == TASKS)
        return DN_BUSY;
    NativeHeader h;
    if (file->file.length < sizeof(h))
        return DN_FORMAT;
    u16 status = fs_read(file, 0, &h, sizeof(h));
    if (!status)
        status = check(&h, file->file.length);
    if (status)
        return status;
    if (h.rights & NATIVE_STREAM)
        return DN_FORMAT;
    BankRef bank;
    u16 owner = NATIVE_OWNER_FIRST + i;
    status = bank_claim(owner, 1, &bank);
    if (status)
        return status;
    status = native_load(owner, &bank, file);
    if (status) {
        bank_release(owner, &bank);
        return status;
    }
    activate(i, &h, &bank, file->file.name, file->volume, 0, 0);
    return DN_OK;
}

static u16 copy_package_block(u16 owner, const BankRef *bank, u16 offset, u16 length)
{
    /* bank_write remaps UR6, where the read buffer and this module live. */
    u8 chunk[64];
    for (u16 at = 0; at < length;) {
        u16 count = length - at < sizeof(chunk) ? length - at : sizeof(chunk);
        memcpy(chunk, package_block.bytes + at, count);
        u16 status = bank_write(owner, bank, offset + at, chunk, count);
        if (status)
            return status;
        at += count;
    }
    return DN_OK;
}

static u16 package_read(const NativePackage *file, u16 block)
{
    u32 lba = file->lba + block;
    return file->device == PRIMARY ? ide_read_lba(lba, &package_block) :
                                     fd_read_lba(file->device, (u16)lba, &package_block);
}

static u16 start_package(const NativePackage *file)
{
    if (safe_mode)
        return DN_DENIED;
    u8 i = free_task();
    if (i == TASKS)
        return DN_BUSY;
    u16 sectors = file->sectors;
    u32 limit = file->device == PRIMARY ? 0x10000000UL : FD1_SECTORS;
    if (file->device >= VOLUME_COUNT || !sectors || file->lba >= limit ||
        sectors > limit - file->lba ||
        file->lba < (file->device == PRIMARY ? DN_IDE_SECTORS : 1))
        return DN_FORMAT;
    u16 status = package_read(file, 0);
    if (status)
        return status;
    NativeHeader h;
    memcpy(&h, &package_block, sizeof(h));
    if (h.text > BANK_BYTES || h.data > BANK_BYTES)
        return DN_FORMAT;
    u16 length = NATIVE_HEADER + h.text + h.data;
    if (length > BANK_BYTES || !(h.rights & NATIVE_STREAM))
        return DN_FORMAT;
    status = check(&h, length);
    if (status)
        return status;
    u16 first = (length + SECTOR_BYTES - 1) / SECTOR_BYTES;
    if (sectors <= first)
        return DN_FORMAT;

    BankRef bank;
    u16 owner = NATIVE_OWNER_FIRST + i;
    status = bank_claim(owner, 1, &bank);
    if (status)
        return status;
    u16 crc = CRC_START;
    for (u16 offset = 0; offset < length && !status; offset += SECTOR_BYTES) {
        if (offset)
            status = package_read(file, offset / SECTOR_BYTES);
        if (!status) {
            u16 count = length - offset < SECTOR_BYTES ? length - offset : SECTOR_BYTES;
            u16 skip = offset ? 0 : NATIVE_HEADER;
            crc = crc16(crc, package_block.bytes + skip, count - skip);
            status = copy_package_block(owner, &bank, offset, count);
        }
    }
    if (!status && h.reserved != crc)
        status = DN_CRC;
    if (!status && h.bss) {
        memset(&package_block, 0, sizeof(package_block));
        for (u16 left = h.bss, offset = length; left && !status;) {
            u16 count = left < SECTOR_BYTES ? left : SECTOR_BYTES;
            status = copy_package_block(owner, &bank, offset, count);
            left -= count;
            offset += count;
        }
    }
    if (status) {
        bank_release(owner, &bank);
        return status;
    }
    /* STREAM switches all banks and owns the controller until it exits.
       Never reuse the saved head position after a game moved the drive. */
    if (file->device!=PRIMARY) module_drop(MOD_DISK_MEDIA);
    activate(i, &h, &bank, file->name, file->device, file->lba + first, sectors - first);
    return DN_OK;
}

static u16 note_owner, note_end;
static u8 timed;
static u16 play_period(u16 owner, u16 divisor)
{
    if (note_owner && note_owner!=owner) return DN_BUSY;
    if (!divisor) {
        timed=0;
        if (note_owner && !alarm_state.ringing && !gallery_owner) {
            MMIO16(PIT_CONTROL)=0266;
            MMIO16(PIT_MIXER)=0264;
        }
        note_owner=0;
        return DN_OK;
    }
    if (alarm_state.ringing || gallery_owner || !system_sound) return DN_BUSY;
    timed=0;
    MMIO16(PIT_CONTROL)=0266;
    MMIO16(0161014)=(u8)divisor;
    MMIO16(0161014)=divisor>>8;
    MMIO16(PIT_MIXER)=0234;
    MMIO16(0161024)=12;
    note_owner=owner;
    return DN_OK;
}

static u16 tone(u16 owner,u16 key)
{
    static const u16 periods[]={0,3822,3405,3034,2863,2551,2273,2025,1911};
    return key>8 ? DN_INVALID : play_period(owner,periods[key]);
}

static void release_screen(u16 owner)
{
    if (owner==screen_owner) {
        module_call(MOD_SDK_VIDEO,0,0);
        screen_owner=native_key=native_capture=0;
    } else {
        SdkCall req={.owner=owner};
        module_call(MOD_SDK_VIDEO,SDK_DISCARD,&req);
        hidden&=~(1<<(owner-NATIVE_OWNER_FIRST));
    }
    if (!hidden && !screen_owner) module_drop(MOD_SDK_VIDEO);
}
static u16 sdk_operation(Task *task,SdkCall *req)
{
    u16 op=req->ctx->r[0],owner=req->owner;
    if ((op>=SDK_BANKS && op<=SDK_END) || op>=SDK_MUSIC) {
        if (!(task->rights & (op>=SDK_MUSIC ? NATIVE_ARGON : op<SDK_ENTRY ? NATIVE_INFO : NATIVE_FILES))) return DN_DENIED;
        store_users|=1<<(owner-NATIVE_OWNER_FIRST);
        return module_call(MOD_SDK_STORE,op,req);
    }
    if (op==SDK_TONE) {
        if (!(task->rights & NATIVE_CONSOLE)) return DN_DENIED;
        u16 hz=req->ctx->r[1], ticks=req->ctx->r[2];
        if (!hz && !ticks) return tone(owner,0);
        if (hz<40 || hz>5000 || !ticks || ticks>240) return DN_INVALID;
        u16 status=play_period(owner,(2000000UL+hz/2)/hz);
        if (!status) { timed=1; note_end=clock_quarters+ticks; }
        return status;
    }
    if (op>=SDK_OPEN && op<=SDK_ABORT) {
        if (!(task->rights & NATIVE_FILES)) return DN_DENIED;
        u8 bit=1<<(owner-NATIVE_OWNER_FIRST);
        if (op!=SDK_OPEN && !(file_users&bit)) return DN_INVALID;
        u16 status=module_call(MOD_SDK_FILES,op,req);
        if (op==SDK_OPEN && !status) file_users|=bit;
        if (op==SDK_CLOSE || op==SDK_ABORT) file_users&=~bit;
        if (!file_users) module_drop(MOD_SDK_FILES);
        return status;
    }
    if (!(task->rights & NATIVE_SCREEN)) return DN_DENIED;
    u8 bit=1<<(owner-NATIVE_OWNER_FIRST);
    if (op==SDK_FOCUS) {
        req->result=screen_owner==owner;
        return DN_OK;
    }
    if (op==SDK_SCREEN && !req->ctx->r[1]) {
        if (screen_owner!=owner && !(hidden&bit)) return DN_DENIED;
        release_screen(owner);
        return DN_OK;
    }
    if (op==SDK_SCREEN || op==SDK_RESTORE) {
        if (op==SDK_RESTORE && !(hidden&bit)) return screen_owner==owner ? DN_OK : DN_DENIED;
        if ((op==SDK_SCREEN && (hidden&bit)) || screen_owner || gallery_owner ||
            window_active || graphics_active || tool_mode || chooser || native_capture)
            return DN_BUSY;
        u16 status=module_call(MOD_SDK_VIDEO,op,req);
        if (!status) {
            screen_owner=owner;
            hidden&=~bit;
            native_key=0;
            native_capture=NATIVE_MANUAL;
        } else if (!hidden) module_drop(MOD_SDK_VIDEO);
        return status;
    }
    if (screen_owner!=owner) return DN_DENIED;
    if (op==SDK_HIDE) {
        u16 status=module_call(MOD_SDK_VIDEO,op,req);
        if (!status) {
            hidden|=bit;
            screen_owner=native_key=native_capture=0;
            editor_redraw();
        }
        return status;
    }
    if (op==SDK_EVENT) { req->ctx->r[1]=native_key; native_key=0; }
    if (op==SDK_KEY) {
        req->result=native_key;
        native_key=0;
        return DN_OK;
    }
    return module_call(MOD_SDK_VIDEO,op,req);
}

static void finish(u8 i, u16 status)
{
    Task *task = &tasks[i];
    BankRef bank = task->bank;
    u16 owner=NATIVE_OWNER_FIRST+i;
    if (owner==screen_owner || (hidden&(1<<i))) release_screen(owner);
    if (store_users & (1<<i)) {
        SdkCall req={.owner=owner};
        module_call(MOD_SDK_STORE,0,&req);
        store_users&=~(1<<i);
        if (!store_users) module_drop(MOD_SDK_STORE);
    }
    if (file_users & (1<<i)) {
        SdkCall req={.owner=owner};
        module_call(MOD_SDK_FILES,SDK_ABORT,&req);
        file_users&=~(1<<i);
        if (!file_users) module_drop(MOD_SDK_FILES);
    }
    tone(NATIVE_OWNER_FIRST+i,0);
    bank_release(NATIVE_OWNER_FIRST + i, &bank);
    if (gallery_owner == NATIVE_OWNER_FIRST + i) {
        module_call(MOD_GALLERY, 0, 0);
        gallery_owner = native_capture = native_key = 0;
        graphics_restore();
    }
    task->live = 0;
    --native_tasks;
    /* The streaming loader evicts VOLUME to acquire a contiguous extent.
       Reopen the system volume before the first agenda tick or profile read. */
    if (!native_tasks && (task->rights & NATIVE_STREAM)) {
        u16 mounted=volume_call(V2_MOUNT,0);
        if (!status) status=mounted;
    }
    native_log(task->name, status);
}

static u16 call(Task *task, u16 owner, const BankRef *bank, NativeContext *c)
{
    if (c->r[0]>=SDK_SCREEN && c->r[0]<=SDK_LINK) {
        SdkCall req={.owner=owner,.program=*bank,.ctx=c,.limit=task->data_end};
        u16 status=sdk_operation(task,&req);
        c->r[1]=status ? (u16)(-1-status) : req.result;
        return status;
    }
    switch (c->r[0]) {
    case NATIVE_YIELD:
        return DN_OK;
    case NATIVE_SLEEP:
        if (c->r[1] > 60)
            return DN_INVALID;
        task->wake = clock_seconds + c->r[1];
        task->asleep = c->r[1] != 0;
        return DN_OK;
    case NATIVE_SYSINFO:
        if (!(task->rights & NATIVE_INFO))
            return DN_DENIED;
        c->r[1] = DN_RELEASE_CODE;
        c->r[2] = NATIVE_ABI;
        c->r[3] = native_tasks;
        return DN_OK;
    case NATIVE_MEMINFO:
        if (!(task->rights & NATIVE_INFO))
            return DN_DENIED;
        c->r[1] = ram_banks;
        c->r[2] = bank_available();
        return DN_OK;
    case NATIVE_DISK: {
        if (!(task->rights & NATIVE_INFO))
            return DN_DENIED;
        VolumeRequest info;
        u16 status = volume_call(V2_MOUNT, 0);
        if (!status)
            status = volume_call(V2_INFO, &info);
        if (!status) {
            c->r[1] = (u16)(info.bytes >> 1);
            c->r[2] = info.count;
            c->r[3] = (u16)(info.bytes >> 17);
        }
        return status;
    }
    case NATIVE_VIEW: {
        if (!(task->rights & NATIVE_GALLERY))
            return DN_DENIED;
        if (screen_owner || (gallery_owner && gallery_owner != owner) || tool_mode || window_active)
            return DN_BUSY;
        if (c->r[1] > (((c->r[2] & 0xfffe) == 256) ? LESSON_SLIDES : TOUR_SLIDES))
            return DN_INVALID;
        u8 previous_capture = native_capture;
        native_capture = task->capture;
        u16 status = module_call(MOD_GALLERY, c->r[1], (void *)c->r[2]);
        if (!status) {
            if (!c->r[1])
                graphics_restore();
            gallery_owner = owner;
            if (native_capture == NATIVE_LANGUAGE) {
                editor_redraw();
                ui_status("Презентация", rtc_now);
            }
        } else {
            native_capture = previous_capture;
        }
        return status;
    }
    case NATIVE_KEY:
        if (gallery_owner != owner)
            return DN_DENIED;
        c->r[1] = native_key;
        native_key = 0;
        return DN_OK;
    case NATIVE_MUTE:
        return gallery_owner == owner ? module_call(MOD_GALLERY, GALLERY_MUTE, 0) : DN_DENIED;
    case NATIVE_PULSE:
        return gallery_owner == owner ? DN_OK : DN_DENIED;
    case NATIVE_NUMBER:
        if (!(task->rights & NATIVE_CONSOLE)) return DN_DENIED;
        if ((i16)c->r[1]<0) { ui_put('-'); ui_number(0u-c->r[1]); }
        else ui_number(c->r[1]);
        ui_put('\n');
        return DN_OK;
    case NATIVE_BAR:
        if (!(task->rights & NATIVE_CONSOLE)) return DN_DENIED;
        if (c->r[1]>60) return DN_INVALID;
        for (u16 k=0;k<c->r[1];++k) ui_put('#');
        ui_put('\n');
        return DN_OK;
    case NATIVE_TICKS:
        if (!(task->rights & NATIVE_INFO)) return DN_DENIED;
        c->r[1]=clock_quarters & 32767;
        return DN_OK;
    case NATIVE_NOTE:
        if (!(task->rights & NATIVE_CONSOLE)) return DN_DENIED;
        return tone(owner,c->r[1]);
    case NATIVE_PUT:
        if (!(task->rights & NATIVE_CONSOLE))
            return DN_DENIED;
        if (c->r[1] < NATIVE_TEXT || c->r[1] > task->data_end ||
            c->r[2] > 96 || c->r[2] > task->data_end - c->r[1])
            return DN_INVALID;
        return native_print(owner, bank, c->r[1], c->r[2]);
    case WRITE: case COPY: case RENAME: case DELETE: case EXEC: case CANCEL:
        return DN_DENIED;
    default:
        return DN_UNSUPPORTED;
    }
}

static void step(void)
{
    if (note_owner && ((timed && (i16)(clock_quarters-note_end)>=0) || !system_sound || alarm_state.ringing || gallery_owner)) tone(note_owner,0);
    if (gallery_owner && native_capture == NATIVE_MANUAL && graphics_active && !(++mouse_pace & 31)) {
        MousePacket p;
        if (mouse_read(&p)) {
            u8 pressed = p.buttons & ~mouse_buttons;
            mouse_buttons = p.buttons;
            if (!native_key && pressed)
                native_key = pressed & 040 ? KEY_RIGHT : KEY_LEFT;
        }
    }
    for (u8 tries = 0; tries < TASKS; ++tries) {
        u8 i = next_task;
        next_task = (next_task + 1) % TASKS;
        Task *task = &tasks[i];
        if (task->live && task->stopping) {
            finish(i, DN_CANCELLED);
            return;
        }
        if (!task->live || (task->asleep && (i16)(clock_seconds - task->wake) < 0))
            continue;
        task->asleep = 0;
        NativeContext c = task->context;
        BankRef bank = task->bank;
        u16 owner = NATIVE_OWNER_FIRST + i;
        /* With 2 MiB the streaming game needs the last contiguous bank.
           Keep the panel pixels and state. Reload its code on return. */
        if (task->stream_start) {
            task->stream_start = 0;
            module_drop(MOD_PANEL);
            panel.rebuild = 1;
        }
        u16 status = native_run(owner, &bank, &c);
        if (status || ((c.sp | c.pc) & 1) || c.sp < task->floor + 4 ||
            c.sp > NATIVE_TOP || c.pc < NATIVE_TEXT + 2 || c.pc > task->text_end) {
            finish(i, DN_IO);
        } else if (c.r[0] == NATIVE_EXIT) {
            finish(i, c.r[1] ? DN_IO : DN_DONE);
        } else if (c.pc == task->text_end) {
            finish(i, DN_FORMAT);
        } else {
            c.r[0] = call(task, owner, &bank, &c);
            c.psw = 0340 | (c.psw & 017);
            task->context = c;
        }
        return;
    }
}

static u16 control(const NativeControl *request)
{
    for (u8 i = 0; i < TASKS; ++i) {
        Task *task = &tasks[i];
        if (!task->live || task->volume != request->file.volume ||
            !text_equal(task->name, request->file.file.name))
            continue;
        if (!(task->rights & NATIVE_GALLERY))
            return request->mode == NATIVE_LANGUAGE ? DN_OK : DN_UNSUPPORTED;
        task->capture = request->mode;
        if (gallery_owner == NATIVE_OWNER_FIRST + i) {
            native_capture = task->capture;
            native_key = mouse_buttons = 0;
            if (graphics_active)
                module_call(MOD_GALLERY, GALLERY_INPUT, 0);
        }
        return DN_OK;
    }
    return DN_MISSING;
}

u16 module_main(u16 op, void *arg)
{
    if (op==NATIVE_RETURN_INPUT && screen_owner) {
        finish(screen_owner-NATIVE_OWNER_FIRST,DN_CANCELLED);
        return DN_OK;
    }
    if (op == NATIVE_RETURN_INPUT && gallery_owner) {
        Task *task = &tasks[gallery_owner - NATIVE_OWNER_FIRST];
        NativeControl request = { .mode = NATIVE_LANGUAGE };
        request.file.volume = task->volume;
        text_copy(request.file.file.name, task->name, NAME_CAP);
        u16 status = control(&request);
        editor_redraw();
        ui_status("Презентация", rtc_now);
        return status;
    }
    if (op == NATIVE_CONTROL)
        return control(arg);
    if (op == NATIVE_START)
        return start(arg);
    if (op == NATIVE_START_PACKAGE)
        return start_package(arg);
    if (op == NATIVE_STEP) {
        step();
        return DN_OK;
    }
    if (op == NATIVE_CANCEL) {
        for (u8 i = 0; i < TASKS; ++i)
            if (tasks[i].live)
                finish(i, DN_CANCELLED);
        return DN_OK;
    }
    if (op == NATIVE_LIST) {
        NativeTaskInfo *rows = arg;
        for (u8 i = 0; i < TASKS; ++i) {
            const Task *task = &tasks[i];
            rows[i].bank = task->bank;
            text_copy(rows[i].name, task->name, sizeof(rows[i].name));
            rows[i].state = !task->live ? TASK_EMPTY : task->stopping ? TASK_STOPPING :
                task->asleep ? TASK_ASLEEP : TASK_READY;
        }
        return DN_OK;
    }
    if (op == NATIVE_STOP) {
        const NativeStop *stop = arg;
        if (stop->slot >= TASKS)
            return DN_INVALID;
        Task *task = &tasks[stop->slot];
        if (!task->live || memcmp(&task->bank, &stop->bank, sizeof(task->bank)))
            return DN_STALE;
        if (stop->force)
            finish(stop->slot, DN_CANCELLED);
        else
            task->stopping = 1;
        return DN_OK;
    }
    return DN_UNSUPPORTED;
}
