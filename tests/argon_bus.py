"""Count real register accesses in a private NeonBTL build, without changing timing."""
def instrument(source, runner, target):
    code = source.read_text(encoding='utf-8-sig')
    first = 'uint16_t ArgonCard::read(unsigned r, bool consume)\n{'
    second = 'void ArgonCard::write(unsigned r, uint16_t value, bool word)\n{'
    ticks = 'int ArgonCard::soundTick()\n{'
    assert all(code.count(m)==1 for m in [first,second,ticks])
    code = '#include <cstdio>\nstatic unsigned bus[65];\n' + code
    code = code.replace(first,first+'\n    if (r < 32) ++bus[r];')
    code = code.replace(second,second+'\n    if (r < 32) ++bus[32+r];')
    code = code.replace(ticks,ticks+'\n    ++bus[64];')
    target.write_text(code + '''
void argon_stats() {
    for (auto &n : bus) { printf("%u ",n); n=0; }
    puts("");
}
''')
    marker = '        else if (cmd == "shot")'
    assert runner.count(marker)==1
    return runner.replace(marker, '        else if (cmd == "argonstats") { extern void argon_stats(); argon_stats(); }\n'+marker)
