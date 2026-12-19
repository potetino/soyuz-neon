"""Optional probes in a private NeonBTL build. Normal play never forces dirty flags."""
from pathlib import Path


def instrument(board, runner, dest):
    source = Path(board).read_text(encoding="utf-8-sig")
    marker = '#include <algorithm>'
    assert source.count(marker) == 1
    source = source.replace(marker, marker + """
static a2card *observed;
static unsigned lines, polls, words, a2ticks, forced;
static unsigned lastWord, minGap = ~0u;
void a2_probe(int command) {
    if (!observed) { puts("no card"); return; }
    a2card *c = observed;
    if (command == 1) {
        unsigned pending = 0;
        for (int y=0; y<192; ++y) pending += c->dirty[y]!=0;
        printf("%u %u %u %u %u %u %u %u %u %u\\n", a2ticks, lines, polls, words,
               pending, c->frame, (unsigned)c->cpu.cycles, (unsigned)c->ctl, (unsigned)c->vbg, minGap);
    } else if (command == 5) {
        // Read-only inspection of the drive and its NIB data, including track gaps.
        const auto &d = c->drv[0];
        printf("%u %u %u %u %u %u\\n", (unsigned)d.inserted, (unsigned)d.fmt, (unsigned)d.wp,
               (unsigned)d.base, (unsigned)d.ht, (unsigned)c->cpu.pc);
        if (d.inserted && d.fmt == A2F_NIB && d.base <= A2_DPOOL - 35 * A2_NIBTRK)
            for (int y = 0; y < 35; ++y) {
                for (int i = 0; i < A2_NIBTRK; ++i)
                    printf("%02x", c->dpool[d.base + y * A2_NIBTRK + i]);
                puts("");
            }
    } else if (command == 4) {
        // Optional firmware staging model. No electrical or DMA timing model.
        c->vbg = 1;
    } else if (command == 2) {
        // Only for the synthetic saturation test, after real play.
        forced = 1;
        for (int y=0; y<192; ++y) c->dirty[y] = 1;
    } else if (command == 3) {
        for (int y=0; y<192; ++y) {
            printf("%02x", c->lfmt[y]);
            for (int x=0; x<A2_INNER; ++x) printf("%02x", c->cur[y][x]);
            puts("");
        }
    }
}
""")
    marker = 'a2card_run_us(m_pA2Card, 2);'
    assert source.count(marker) == 1
    source = source.replace(marker, 'observed=m_pA2Card; ++a2ticks; ' + marker +
                            ' if (observed->vbg) a2card_vid_step(observed);')
    marker = 'return a2card_bus_read(m_pA2Card, (address >> 1) & 31);'
    assert source.count(marker) == 1
    source = source.replace(marker, """{
        int reg = (address >> 1) & 31;
        int y = m_pA2Card->vline;
        uint16_t value;
        if (reg == A2R_VID && m_pA2Card->vbg) {
            value = a2card_peek(m_pA2Card, reg);
            a2card_vid_after(m_pA2Card, value == 0xffff);
        } else value = a2card_bus_read(m_pA2Card, reg);
        if (reg == A2R_VID) {
            if (y < 0) ++polls;
            else {
                ++words;
                unsigned gap = a2ticks - lastWord;
                if (gap < minGap) minGap = gap;
                lastWord = a2ticks;
                if (m_pA2Card->vline < 0) {
                    ++lines;
                    if (forced) m_pA2Card->dirty[y]=1;
                }
            }
        }
        return value;
    }""")
    dest.write_text(source)
    marker = '        else if (cmd == "shot")'
    assert runner.count(marker) == 1
    return runner.replace(marker, '''        else if (cmd == "a2probe") {
            extern void a2_probe(int);
            a2_probe(atoi(arg.c_str()));
        }
''' + marker)
