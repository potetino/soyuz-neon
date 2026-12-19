#ifndef DN_MUSIC_H
#define DN_MUSIC_H

#include "window.h"

enum MusicOp { MUSIC_LOAD, MUSIC_DRAW, MUSIC_PICK, MUSIC_BUTTON, MUSIC_OPEN, MUSIC_TIME };
enum { MUSIC_PSG = 0x200, MUSIC_PLAY };
#define PSG_HEADER 16
typedef struct {
    char name[NAME_CAP];
    u8 play, device;
    u16 id, crc;
    u32 bytes;
} MusicFile;

/* MUSIC_BUTTON returns a tagged key in r0. Untagged values are DN statuses. */
enum MusicDirOp { DIR_INIT, DIR_GET, DIR_CHOOSE, DIR_DRAW };
enum MusicDirResult { DIR_CHANGED = 0x280, DIR_BROWSING, DIR_RETURN };
typedef struct {
    u16 folder, serial;
    u8 device;
    char caption[29];
} MusicRoot;
#define MUSIC_STOP 3
#define MUSIC_ADVANCE 255
#define MUSIC_SKIP 254
#define MUSIC_HIT 0x100
enum { MUSIC_FIRST = 6, MUSIC_ROWS = 8 };
typedef struct {
    const char *line;
    char name[NAME_CAP];
    u8 key, row, play;
} MusicChoice;

/* The two overlays share UR6. Pass a snapshot on the stack, never bank pointers. */
typedef struct {
    char song[NAME_CAP];
    u8 connected, dialing, log, busy, playing, continuous;
} MusicView;
#endif
