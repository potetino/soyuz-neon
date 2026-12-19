#include "tools_ui.h"
#include "tree_copy.h"
#include "v2_file.h"

#define DEPTH_LIMIT 16

typedef struct { u16 from, to, next; } Folder;

static Folder folders[DEPTH_LIMIT];
static u16 depth, staging, slots;
static u32 space;
static u8 copying, source_device, target_device;
static char destination[NAME_CAP];

static u16 discard(void)
{
    if (copying) {
        module_call(MOD_TOOLS, TOOL_TRANSFER_CANCEL, 0);
        copying = 0;
    }
    u16 status = staging ? v2_discard_on(target_device, staging) : DN_OK;
    if (!status)
        staging = depth = 0;
    return status;
}

static u16 begin(const BrowserTransfer *request)
{
    if (staging || depth)
        return DN_BUSY;
    VolumeRequest item = {.id = request->source.id};
    u16 status = volume_on(request->source.device, V2_GET, &item);
    if (status)
        return status;
    if (item.serial != request->source.serial || item.kind != V2_DIRECTORY ||
        item.parent != request->source.parent ||
        !text_equal(item.name, request->source.name))
        return DN_STALE;
    target_device = request->destination;
    u16 parent = request->parent;
    for (u16 n = 0; parent && request->source.device == target_device; ++n) {
        if (parent == item.id)
            return DN_DENIED;
        if (n == V2_MAX_SLOTS)
            return DN_FORMAT;
        VolumeRequest ancestor = {.id = parent};
        status = volume_on(target_device, V2_GET, &ancestor);
        if (status || ancestor.kind != V2_DIRECTORY)
            return status ? status : DN_INVALID;
        parent = ancestor.parent;
    }
    /* Scan cooperatively before creating even the staging directory.
       Reuse the same bounded depth stack in both passes. The writer still
       checks contiguous extents and write access when each file is begun. */
    VolumeRequest info;
    status = volume_on(target_device, V2_INFO, &info);
    if (status) return status;
    if (!info.flags) return DN_READ_ONLY;
    if (!info.parent) return DN_SLOT_LIMIT;
    slots = info.parent - 1;
    space = info.offset;
    source_device = request->source.device;
    depth = 1;
    folders[0] = (Folder){.from = item.id, .to = request->parent};
    text_copy(destination, request->name, sizeof(destination));
    return DN_OK;
}

static u16 start_copy(void)
{
    char temporary[] = "COPYTMP0";
    u16 status;
    VolumeRequest created;
    do {
        created.parent = folders[0].to;
        text_copy(created.name, temporary, NAME_CAP);
        status = volume_on(target_device, V2_MKDIR, &created);
    } while (status == DN_EXISTS && temporary[7]++ < '9');
    if (status)
        return status;
    staging = created.id;
    depth = 1;
    folders[0].next = 0;
    folders[0].to = staging;
    return DN_BUSY;
}

static u16 step(void)
{
    if (!depth)
        return DN_MISSING;
    if (copying) {
        u16 status = module_call(MOD_TOOLS, TOOL_TRANSFER_STEP, 0);
        if (status == DN_DONE) {
            copying = 0;
            return DN_BUSY;
        }
        return status;
    }
    Folder *active = &folders[depth - 1];
    VolumeRequest item = {.parent = active->from, .id = active->next};
    u16 status = volume_on(source_device, V2_NEXT, &item);
    if (status == DN_MISSING) {
        if (--depth)
            return DN_BUSY;
        if (!staging) return start_copy();
        item.id = staging;
        text_copy(item.name, destination, sizeof(item.name));
        status = volume_on(target_device, V2_RENAME, &item);
        if (status)
            return status;
        staging = 0;
        return DN_DONE;
    }
    if (status)
        return status;
    active->next = item.id;
    if (!staging) {
        if (!slots) return DN_SLOT_LIMIT;
        --slots;
        if (item.kind == V2_DIRECTORY) {
            if (depth == DEPTH_LIMIT) return DN_TREE_DEPTH;
            folders[depth++] = (Folder){.from = item.id};
        } else {
            u32 sectors = (item.bytes >> 9) + !!(item.bytes & 511);
            if (sectors > space) return DN_FULL;
            space -= sectors;
        }
        return DN_BUSY;
    }
    if (item.kind == V2_DIRECTORY) {
        if (depth == DEPTH_LIMIT)
            return DN_FULL;
        VolumeRequest child;
        child.parent = active->to;
        text_copy(child.name, item.name, NAME_CAP);
        status = volume_on(target_device, V2_MKDIR, &child);
        if (!status)
            folders[depth++] = (Folder){.from = item.id, .to = child.id};
    } else {
        BrowserTransfer child = {.source = item, .parent = active->to, .destination = target_device};
        text_copy(child.name, item.name, sizeof(child.name));
        status = module_call(MOD_TOOLS, TOOL_TRANSFER_BEGIN, &child);
        copying = !status;
    }
    return status ? status : DN_BUSY;
}

u16 module_main(u16 op, void *arg)
{
    if (op == TREE_BEGIN)
        return begin(arg);
    if (op == TREE_CANCEL) {
        u16 status = discard();
        return status ? status : DN_CANCELLED;
    }
    if (op == TREE_STEP) {
        u16 status = step();
        if (status != DN_BUSY && status != DN_DONE)
            discard();
        return status;
    }
    return DN_INVALID;
}
