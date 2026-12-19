#ifndef DN_PROGRAMS_H
#define DN_PROGRAMS_H

#include "storage.h"

enum ProgramOp { PROGRAM_LIST, PROGRAM_RUN, PROGRAM_TRANSFER, PROGRAM_FILES_LINE, PROGRAM_NATIVE_LINE,
                 PROGRAM_RUN_FILE, PROGRAM_SYSTEM_LINE };

u16 program_request(u16 op, const char *line);
#endif
