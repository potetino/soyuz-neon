// @ru Страницы памяти
// @en Banked data
// @aliases страницы памяти
// @info Банк данных и поток DNFS
#include "neon.h"
// Успех проверяем после каждого шага. Файл не заменяет одноименный.
int main(void) {
    int rc = neon_banks(2);
    int n = 0;
    int i = 0;
    int total = 0;
    int v = 0;
    if (rc == 0) {
        // Номера банков принадлежат программе, это не физические адреса.
        neon_poke(1, 8191, 77);
        neon_print("BANK = ");
        neon_number(neon_peek(1, 8191));
        // Последний аргумент 2 резервирует два банка для новой записи.
        rc = neon_stream("DOCS/PAGES.BIN", 0, 2);
        if (rc == 0) {
            for (i = 0; i < 18; i++) {
                // Меняем первый байт каждого из 18 блоков по 512 байт.
                neon_poke(0, 0, i);
                n = neon_push(0, 0, 512);
            }
            // При любой ошибке записи публикация будет отменена.
            rc = neon_end(1);
        }
        neon_print("SAVE = ");
        neon_number(rc);
        // Нулевая квота открывает существующий файл для чтения.
        rc = neon_stream("DOCS/PAGES.BIN", 0, 0);
        if (rc == 0) {
            n = neon_pull(1, 0);
            while (n > 0) {
                total = total + n;
                v = neon_peek(1, 0);
                n = neon_pull(1, 0);
            }
            rc = neon_end(1);
            neon_print("CRC = ");
            neon_number(rc);
            neon_print("BYTES = ");
            neon_number(total);
            neon_print("LAST = ");
            neon_number(v);
        }
        // Выводим номер первой записи и первый байт имени CP866.
        n = neon_entry("DOCS", 0, 0);
        if (n > 0) {
            neon_print("NAME = ");
            neon_number(neon_name(0));
        }
        neon_banks(0);
    }
    return 0;
}
