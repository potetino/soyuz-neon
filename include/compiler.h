#ifndef NEON_COMPILER
#define NEON_COMPILER
#include "abi.h"
#include "banks.h"
#define NCC_OWNER 36
#include "volume2.h"
#define STUDIO_HELP 50
enum CompileOp { CC_INIT=1, CC_LINE, CC_END, CC_READ, CC_INFO, CC_HELP, CC_ERROR, CC_HEADER };
typedef struct {
    BankRef output;
    char id[9];
    u16 line, bytes, error, offset, folder, more;
} Compilation;
enum PackageOp { PKG_CHECK=1, PKG_COPY, PKG_BUILD, PKG_REBUILD };
typedef struct {
    u16 parent;
    VolumeRequest source;
} PackageCopy;
static inline u16 package_call(u16 op, void *arg)
{
    u16 status = module_call(MOD_PACKAGE, op, arg);
    module_drop(MOD_PACKAGE);
    return status;
}
#endif
