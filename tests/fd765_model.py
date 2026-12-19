"""Optional faults for a private NeonBTL runner, activated only after ROM boot.
Modes 1/2 isolate early SENSE and wrong density. Mode 3 combines delays,
ready-change, one bad read and real head position. Modes 4/5/6 test permanent
read error, stuck controller and write protection. Mode 7 tests a lost result.
8/9: transient NOT READY on selection / first two data requests. 10: bad
sector inside a game. 11: a 77-step recalibration. 12: burst read refusal.
This is a protocol test, not a timing-accurate model of a physical drive.
"""

def instrument(source, runner, target):
    data = source.read_text(encoding="utf-8-sig")
    def edit(old, new):
        nonlocal data
        if data.count(old) != 1:
            raise ValueError("Floppy.cpp hook changed: "+old)
        data = data.replace(old, new)

    hook = 'void CFloppyController::Reset()\n{'
    edit(hook, r"""
struct FdTest {
    int mode, density, configured, calibrated[2], track[2], motion, pending, delay;
    unsigned reads, writes, invalid, wrong, resets, injected, seeks, complete, steps;
    unsigned sectors, burst, span, bad;
} static ft;
void FdTestMode(int mode) { ft = {}; ft.mode=mode; }
void FdTestRun() { printf("span %u %u %u\n",ft.sectors,ft.burst,ft.bad); }
void FdTestStats() {
    printf("fd %u %u %u %u %u %u %u %u %u\n",ft.reads,ft.writes,ft.invalid,
        ft.wrong,ft.resets,ft.injected,ft.seeks,ft.complete,ft.steps);
}
""" + hook + """
    if (ft.mode) {
        ++ft.resets;
        ft.configured=ft.calibrated[0]=ft.calibrated[1]=ft.motion=ft.pending=ft.delay=0;
    }""")
    edit('uint8_t /*density*/', 'uint8_t density')
    edit('    m_drive = drive & 1;', '    ft.density=density;\n    m_drive = drive & 1;')
    hook = 'uint8_t CFloppyController::GetState()\n{'
    edit(hook, hook + """
    if (ft.mode==5) return 0;
    if (ft.delay) { --ft.delay; return 0x10; }""")
    hook = 'void CFloppyController::ExecuteCommand(uint8_t cmd)\n{'
    edit(hook, hook + r"""
    if (ft.mode) {
        int drive=m_drive & 1;
        bool strict=ft.mode>=3;
        if (cmd==FLOPPY_COMMAND_SPECIFY) ft.configured=!(m_command[2]&1);
        if (cmd==FLOPPY_COMMAND_RECALIBRATE || cmd==FLOPPY_COMMAND_SEEK) {
            ++ft.seeks;
            ft.motion=(cmd==FLOPPY_COMMAND_RECALIBRATE)?2:1;
            ft.pending=(ft.motion==2)?0:m_command[2];
            ft.steps=0;
        }
        if (cmd==FLOPPY_COMMAND_SENSE_INTERRUPT_STATUS && (ft.mode==1 || strict) && ft.motion) {
            ++ft.steps;
            m_phase=FLOPPY_PHASE_RESULT;
            m_resultpos=0; m_int=false;
            if (ft.steps==1) {
                m_result[0]=0x80; m_resultlen=1; ++ft.invalid; return;
            }
            m_resultlen=2;
            if (strict && ft.steps==2) {
                m_result[0]=0xc0 | (drive^1); m_result[1]=0; return;
            }
            if (ft.motion==2 && !ft.injected && (ft.mode==8 || ft.mode==11)) {
                m_result[0]=(ft.mode==8?0x68:0x70)|drive;
                m_result[1]=ft.track[drive]; ft.motion=0;
                ++ft.injected; ++ft.complete; return;
            }
            if (ft.motion==2 && ft.configured) ft.calibrated[drive]=1;
            ft.track[drive]=ft.pending;
            ft.motion=0;
            m_result[0]=(IsAttached(drive)?0x20:0x68) | drive;
            m_result[1]=ft.track[drive];
            ++ft.complete;
            return;
        }
        if (cmd==FLOPPY_COMMAND_READ_DATA || cmd==FLOPPY_COMMAND_WRITE_DATA) {
            bool write=cmd==FLOPPY_COMMAND_WRITE_DATA;
            if (write) ++ft.writes; else ++ft.reads;
            int st1=0;
            uint16_t lba=(m_command[2]*2+m_command[3])*10+m_command[4]-1;
            if (!write && ft.mode==9 && ft.injected<2) {
                m_phase=FLOPPY_PHASE_RESULT; m_resultpos=0; m_resultlen=7;
                m_result[0]=0x48|drive; m_result[1]=m_result[2]=0;
                ++ft.injected; return;
            }
            if (!write) {
                ft.sectors+=ft.span;
                if (ft.span>1) ++ft.burst;
            }
            if (!ft.span || ft.span>4 || m_command[4]<1 ||
                m_command[4]+ft.span>11 || (write && ft.span!=1)) {
                ++ft.bad; st1=4;
            }
            if ((ft.mode>=2 && !ft.density) ||
                (strict && (!ft.calibrated[drive] || !ft.configured || ft.motion ||
                ft.track[drive]!=m_command[2] || (m_command[1]&3)!=drive ||
                !m_motor || m_side!=m_command[3]))) {
                ++ft.wrong; st1=4;  // no matching sector
            } else if (!write && ((ft.mode==10 && lba<=143 && lba+ft.span>143) ||
                                 (ft.mode==12 && ft.span>1 && !ft.injected))) {
                ++ft.injected; st1=0x20;
            } else if (ft.mode==6 && write) {
                ++ft.injected; st1=2;
            } else if (!write && (ft.mode==4 || (ft.mode==3 && !ft.injected))) {
                ++ft.injected; st1=0x20; // data error
            } else if (!write && ft.mode==7 && !ft.injected) {
                ++ft.injected; m_phase=FLOPPY_PHASE_EXEC; return;
            }
            if (st1) {
                m_phase=FLOPPY_PHASE_RESULT; m_resultpos=0; m_resultlen=7;
                m_result[0]=0x40|drive; m_result[1]=st1; m_result[2]=0;
                for (int i=3;i<7;i++) m_result[i]=m_command[i-1];
                return;
            }
            if (strict && ft.reads==2 && !write) ft.delay=21000;
        }
    }""")
    target.write_text(data+'\nvoid FdTestBuffer(unsigned slot) { ft.span=4-(slot&3); }\n')
    marker='        else if (cmd == "key")'
    assert runner.count(marker)==1
    return "void FdTestMode(int); void FdTestStats(); void FdTestRun();\n"+runner.replace(marker, '''
        else if (cmd == "fdmode") FdTestMode(atoi(arg.c_str()));
        else if (cmd == "fdstats") FdTestStats();
        else if (cmd == "fdspan") FdTestRun();
        else if (cmd == "fdremove") g_pBoard->DetachFloppyImage(0);
        else if (cmd == "fdinsert") printf("insert %d\\n",int(g_pBoard->AttachFloppyImage(0,arg.c_str())));
''' + marker)

def count_buffers(source, target):
    code=source.read_text(encoding='utf-8-sig')
    hook='m_nHDbuff = (word & 3);'
    assert code.count(hook)==1
    target.write_text('void FdTestBuffer(unsigned);\n'+code.replace(hook,hook+' FdTestBuffer(word);'))
