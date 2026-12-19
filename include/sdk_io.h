#ifndef NEON_SDK_IO
#define NEON_SDK_IO
#include "native.h"

/* Native register ABI, opcode in R0, arguments in R1..R5. All pointers
   crossing the module window must refer to resident memory. */
enum SdkOp {
    SDK_SCREEN=32, SDK_CLEAR, SDK_PIXEL, SDK_LINE, SDK_RECT, SDK_TEXT,
    SDK_KEY, SDK_MOUSE, SDK_MX, SDK_MY,
    SDK_OPEN, SDK_GETC, SDK_PUTC, SDK_PUTS, SDK_SIZE, SDK_SEEK, SDK_CLOSE,
    SDK_ABORT, SDK_CURSOR, SDK_TONE, SDK_PALETTE, SDK_WINDOW, SDK_BUTTON, SDK_EVENT, SDK_SPRITE, SDK_BUFFER,
    SDK_BANKS, SDK_PEEK, SDK_POKE, SDK_ENTRY, SDK_NAME, SDK_STREAM, SDK_PULL, SDK_PUSH, SDK_END, SDK_HIDE, SDK_RESTORE, SDK_FOCUS, SDK_MENU, SDK_MUSIC, SDK_PSG, SDK_SEND, SDK_RECV, SDK_LINK, SDK_HELP, SDK_DISCARD
};
#define ARGON_SDK 90
typedef struct { char line[61]; u16 index, result; } SdkPort;
#define SDK_DISPLAY 0xf1
typedef struct {
    NativeContext *ctx;
    BankRef program;
    u16 owner, limit, result;
} SdkCall;

/* Copy a NUL-terminated string from the calling DNX bank. The last byte
   of a valid string may coincide with the end of the loaded program. */
static inline u16 sdk_string(const SdkCall *call, u16 ptr, char *out, u16 cap)
{
    if (ptr < NATIVE_TEXT || ptr >= call->limit) return DN_INVALID;
    if (cap > call->limit-ptr) cap=call->limit-ptr;
    u16 status=bank_read(call->owner,&call->program,ptr-APERTURE,out,cap);
    if (status) return status;
    for (u16 i=0; i<cap; ++i)
        if (!out[i]) return DN_OK;
    return DN_TEXT_LIMIT;
}
#endif
