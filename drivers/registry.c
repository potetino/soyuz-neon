#include "knowledge.h"

#define A2_ID 0x4132
#define A2_VER_OFFSET 032
#define A2_SLOT_SIZE 0100

_Static_assert(sizeof(DriverPackage) == 88, "DN driver wire layout");

u16 driver_package_validate(const DriverPackage *p)
{
    if (!p->id[0] || p->id[DEVICE_NAME - 1] || !p->word[0] ||
        p->word[KNOW_NAME - 1] || !p->reply[0] || p->reply[DRIVER_REPLY - 1] ||
        p->magic[0] != 0x4e44 || p->magic[1] != 0x5644 || p->version != 1)
        return DN_FORMAT;
    if (p->start >= PIC_COMMAND && p->start <= UR6 + 2 &&
        !(p->start >= 0161300 && p->end <= 0161377))
        return DN_EXISTS;
    if ((p->start != 0161300 && p->start != 0161500) ||
        p->end != p->start + A2_SLOT_SIZE - 1u ||
        p->vector || p->ram || p->signature != A2_ID || p->probe != 1 || p->status != 2)
        return DN_UNSUPPORTED;
    return DN_OK;
}

u16 driver_package_probe(const DriverPackage *package, u16 *version)
{
    u16 status = driver_package_validate(package);
    if (status)
        return status;
    /* The v1 interpreter can read only A2PICO ID and VER in a verified slot. */
    if (MMIO16(package->start) != package->signature)
        return DN_NO_MEDIA;
    *version = MMIO16(package->start + A2_VER_OFFSET);
    return *version >= package->min_version ? DN_OK : DN_IO;
}
