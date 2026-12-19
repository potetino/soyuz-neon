"""Timing command for the private NeonBTL runner. Does not patch the guest."""
def add_probe(code):
    marker = '        else if (cmd == "key")'
    assert code.count(marker) == 1
    return code.replace(marker, r'''        else if (cmd == "uidelay") {
            // Wait for the input loop to resume, ignoring other modules in UR6.
            // All addresses come from the kernel.symbols for this exact build.
            unsigned poll, dispatch, module, target, scan, budget;
            if (sscanf(arg.c_str(), "%x %x %x %u %x %u", &poll, &dispatch,
                       &module, &target, &scan, &budget) != 6) { puts("invalid"); continue; }
            uint8_t keys[8] = {0};
            if (scan) {
                keys[(scan >> 8) & 7] = scan & 255;
                g_pBoard->UpdateKeyboardMatrix(keys);
            }
            int start = dispatch ? -1 : 0, done = -1, at = 0;
            for (int t=1; t<=int(budget)*FRAME_TICKS; ++t) {
                if (!g_pBoard->SystemTicks(1)) break;
                int tick = g_pBoard->GetFrameTicks();
                if (!tick) ++g_frameCount;
                if (t==FRAME_TICKS) {
                    uint8_t z[8] = {0};
                    if (scan) g_pBoard->UpdateKeyboardMatrix(z);
                    else g_pBoard->MouseMove(0, 0, false, false);
                }
                auto pc = g_pBoard->GetCPU()->GetPC();
                if (done < 0 && pc == (start<0 ? dispatch : poll) &&
                    !g_pBoard->GetCPU()->IsHaltMode() &&
                    g_pBoard->GetWordView(module, false, false, &at)==target) {
                    if (start<0) start=t;
                    else done=t;
                }
                if (done>=0 && t>=2*FRAME_TICKS && !tick) break;
            }
            printf("ui %d %d\n", 2*start, 2*done);
        }
''' + marker)
