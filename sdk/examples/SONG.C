// @ru Пример плеера
// @en Player example
// @aliases пример плеера
// @info Передача файла плееру АРГОН
#include "neon.h"
// Откройте АРГОН и сверните его. Имя берётся из выбранной папки.
// Если файла нет, замените имя на своё. Загрузка асинхронная.
int main(void) {
    int rc = neon_music("AXELF.MID");
    neon_print("PLAY = ");
    neon_number(rc);
    if (rc == 0) {
        neon_sleep(12);
        rc = neon_music("");
        neon_print("STOP = ");
        neon_number(rc);
    }
    return 0;
}
