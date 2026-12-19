// @ru Два кадра
// @en Two frames
// @aliases два кадра,пример спрайта
// @info Смена видеостраниц и вывод спрайтов
#include "neon.h"
// Рисуем в скрытой памяти. Нули маски оставляют фон без изменений.
int frame(int x) {
    neon_clear(1);
    neon_text(24, 18, 7, "ДВА КАДРА  /     ВК меняет кадр");
    neon_line(24, 86, 391, 86, 4);
    // 16 цифр задают восемь строк по восемь точек.
    neon_sprite(x, 74, 6, "1038387C7CFEBA28");
    neon_sprite(83, 58, 15, "0010107C10100000");
    neon_sprite(319, 34, 15, "0010107C10100000");
    return 0;
}
int main(void) {
    int rc = neon_screen(1);
    int key = 0;
    if (rc == 0) {
        rc = neon_buffer(1);
        if (rc == 0) {
            frame(47);
            neon_buffer(2);
            // Пока готовим второй кадр, пользователь видит первый.
            frame(351);
            while (key == 0) {
                key = neon_key();
            }
            neon_buffer(2);
            key = 0;
            while (key == 0) {
                key = neon_key();
            }
            // Сначала освобождаем заднюю страницу, затем весь экран.
            neon_buffer(0);
        }
        neon_screen(0);
    }
    neon_print("FLIP = ");
    neon_number(rc);
    return 0;
}
