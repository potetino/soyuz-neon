"""Prove a guest-initiated VPO cold restart without resetting the emulator."""
from argparse import ArgumentParser
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import shutil

from verify import IDE, LEGACY, ROM, READY, Verify, stack_peak
from verify_dialog import GreetingNeon, byte
from verify_fd1_boot import digest, screenshot
import dnfs2


def check(release, harness, out, ram, legacy, scenario, rounds):
    out.mkdir(parents=True, exist_ok=True)
    rom = LEGACY if legacy else ROM
    loader = release / "SOYUZ-NEON-FD0.dsk"
    report = dict(image=digest(release / IDE), rom=rom.name, emulator=digest(harness),
                  ram=ram, fd0=legacy, scenario=scenario, commands=[], restarts=[])
    with TemporaryDirectory(dir=out) as tmp:
        v = Verify(release, Path(tmp))
        w, cf, _ = v.images("guest")
        fs_before = dnfs2.contents(cf)[1]
        fd = w / "boot.dsk"
        if legacy:
            shutil.copyfile(loader, fd)
        with GreetingNeon(w, cf, fd if legacy else None, ram=ram, rom=rom, harness=harness) as n:
            n.hold_frames = 3
            v.boot(n, ram)
            n.wait(45)

            def snap(tag):
                screenshot(n, w, out / (tag + ".png"))

            def health():
                assert n.word(v.sym["_boot_probe"]) == READY
                assert not n.word(v.sym["_fault_pc"]), n.trace()
                assert n.word(v.sym["_boot_abi"]) == 1
                assert n.word(v.sym["_ram_banks"]) == ram // 8
                assert not byte(v, n, "safe_mode")
                return stack_peak(n, v.sym)

            def ask(text, wait=0, expected="", settle=145):
                n.ask(text, settle)
                screen = v.screen(n)
                print(text, byte(v,n,"group_wait"), screen[-78:], flush=True)
                assert expected in screen and byte(v,n,"group_wait") == wait, (text, screen)
                report['commands'].append(dict(text=text, pending=wait, stack=health()))
                return screen

            def prompt(text):
                screen = ask(text, 1, "Перезагрузить компьютер?")
                assert 'загрузочную дискету в FD0' in screen
                return screen

            def restart(reply):
                # No emulator reset or power control. Trace the ROM RAM test
                # and the falling and rising edges of the kernel's boot marker.
                n.type(reply)
                n.enter()
                start = n.frames
                first_rom = None
                cleared = None
                num = str(len(report['restarts'])+1)
                while n.frames-start < 1600:
                    n.wait(10)
                    elapsed = n.frames-start
                    pc = n.trace()
                    marker = n.word(v.sym["_boot_probe"])
                    if pc.startswith("H ") and int(pc.split()[1][:-1],8)<0o2000 and not first_rom:
                        first_rom = dict(frame=elapsed, trace=pc)
                    if first_rom and not marker and cleared is None:
                        cleared = elapsed
                    if cleared and marker == READY and pc.startswith("U "):
                        break
                    if elapsed == 650:
                        snap("loading-"+num)
                else:
                    snap("failed-"+num)
                    raise AssertionError((first_rom, cleared, pc, marker))
                assert first_rom and 0<first_rom['frame']<=cleared<elapsed
                n.rus = True
                n.wait(65)
                assert not byte(v,n,"group_wait") and not byte(v,n,"window_active")
                assert n.word(v.sym["_trap_count"]) == 1
                assert 'Перезагрузить компьютер?' not in v.screen(n)
                stat = dict(rom=first_rom, cleared=cleared, ready=elapsed, stack=health())
                report['restarts'].append(stat)
                print('RESTART',stat,flush=True)
                ask("Кто ты?", expected="Я «СОЮЗ НЕОН» ПК 11/16.")
                snap("ready-"+num)

            if scenario == 'dialog':
                ask('Справка',expected='Перезагрузка')
                snap('help')
                n.press(0x080)
                n.wait(75)
                ask('Не перезагружай компьютер')
                ask('Перезагрузка нет')
                for word, reply in [('ПЕРЕЗАГРУЗКА','Нет'), ('Перезагрузи компьютер','Отмена'),
                                    ('Перезагрузи систему','да нет'), ('Перезагрузись','АР2'),
                                    ('Перезагрузи','Нет'), ('Неон, перезагрузка','Нет'),
                                    ('Перезапусти компьютер','Нет'),
                                    ('Перезагрузить компьютер','Истекло')]:
                    prompt(word)
                    if reply == 'АР2':
                        n.press(0x080)
                        n.wait(65)
                        assert not byte(v,n,'group_wait') and 'Отменено.' in v.screen(n)
                    elif reply == 'Истекло':
                        n.wait(1650)
                        ask('Да', expected='Отменено.')
                    else:
                        ask(reply, expected='Отменено.')
                snap('cancel')
            if scenario == 'draft':
                ask('Открой редактор')
                ask('Вставь Не терять',expected='Не терять')
                ask('Открой калькулятор')
                ask('Сверни все окна')
                assert byte(v,n,'window_active') == 3 and byte(v,n,'parked') == 1
                assert 'Несохранённый текст' in prompt('Перезагрузка')
                snap('draft')
                ask('Да',expected='Отменено.')
                ask('Переключись на редактор',expected='Не терять')
                snap('preserved')
                ask('Сверни все окна')
                assert 'Несохранённый текст' in prompt('Перезагрузка')
                restart('Не сохраняй')  # generated draft on this private test image
            for idx in range(rounds):
                prompt(('Перезагрузка','Перезагрузи Неон','reboot')[idx%3])
                snap("prompt-"+str(idx+1))
                restart('Да')
        if legacy:
            assert digest(fd)==digest(loader)
        fs_after = dnfs2.contents(cf)[1]
        assert fs_before.keys() == fs_after.keys()
        changed = sorted(k for k in fs_before if fs_before[k]!=fs_after[k])
        print('files changed',changed,flush=True)
        assert not any(k.startswith(('USER/', 'AI/MEMORY/', 'GAMES/')) for k in changed)
        report['files_changed'] = changed
        report['image_unchanged'] = digest(cf)==report['image']
    assert digest(release/IDE)==report['image']
    (out/'result.json').write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n')
    print('PASS',rom.name,ram,scenario,len(report['restarts']),flush=True)


if __name__=='__main__':
    p=ArgumentParser(description=__doc__)
    for name in ('release','harness','output'):
        p.add_argument(name,type=Path)
    p.add_argument('--ram',type=int,default=2048)
    p.add_argument('--legacy',action='store_true')
    p.add_argument('--scenario',choices=['dialog','draft','cold'],default='cold')
    p.add_argument('--rounds',type=int,default=1)
    a=p.parse_args()
    check(a.release.resolve(),a.harness.resolve(),a.output.resolve(),a.ram,a.legacy,a.scenario,a.rounds)
