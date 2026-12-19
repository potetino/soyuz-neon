#include "compiler.h"
#define NCC_FRONT
#include "../sdk/ncc.h"
u16 module_main(u16 op,void *arg)
{
    Compilation *job=arg;
    switch (op) {
    case CC_INIT: output=&job->output; init_code(); return id_size(job->id) ? OK : BAD_ID;
    case CC_LINE: return compile_line((const char *)abi_mailbox.buffer.bytes);
    case CC_END: job->bytes=used; return finish_code();
    case CC_READ:
        if (job->offset>=used) return BAD_NUMBER;
        abi_mailbox.length=used-job->offset;
        if (abi_mailbox.length>512) abi_mailbox.length=512;
        return bank_read(NCC_OWNER,&job->output,job->offset,abi_mailbox.buffer.bytes,abi_mailbox.length);
    }
    return SYNTAX;
}
