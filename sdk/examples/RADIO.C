// @ru Проверка платы
// @en Audio and link
// @aliases проверка платы
// @info Звук АРГОН и состояние TCP
#include "neon.h"
// Сначала откройте АРГОН и сверните окно. Плеер должен быть свободен.
int main(void) {
    int link = neon_link();
    int rc = 0;
    neon_print("LINK = ");
    neon_number(link);
    if (link >= 0) {
        // Включить канал A на секунду. Регистры 14 и 15 закрыты.
        rc = neon_psg(0, 162);
        if (rc == 0) {
            neon_psg(1, 1);
            neon_psg(7, 62);
            neon_psg(8, 12);
            neon_sleep(1);
            neon_psg(8, 0);
        }
        neon_print("PSG = ");
        neon_number(rc);
    }
    return 0;
}
