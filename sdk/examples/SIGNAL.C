// @ru Камертон
// @en Tuning fork
// @aliases камертон,проверка звука
// @info Встроенный таймер ВИ53. Два звука подряд
#include "neon.h"
int main(void) {
    // АРГОН не нужен. Частота в герцах, длительность в четвертях секунды.
    int rc = neon_tone(440, 4);
    if (rc == 0) {
        neon_print("Ля 440 Гц\n");
        // Задача спит. ОС гасит ноту даже во время сна приложения.
        neon_sleep(2);
        rc = neon_tone(880, 2);
        if (rc == 0) {
            neon_print("Ля 880 Гц\n");
            neon_sleep(2);
        }
    }
    if (rc < 0) {
        neon_print("Звук недоступен\n");
    }
    return 0;
}
