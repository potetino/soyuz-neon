// @ru Световое перо
// @en Light pen
// @aliases световое перо,рисование
// @info Мышь рисует след. Стрелки двигают перо
// Урок 6. Опрос кнопок, координат и клавиш в одном цикле.
#include "neon.h"
int main(void) {
    int rc = neon_screen(1);
    int x = 208;
    int y = 75;
    int px = 208;
    int py = 75;
    int key = 0;
    int btn = 0;
    int col = 6;
    int count = 0;
    int oldbtn = 0;
    int oldx = 0;
    int oldy = 0;
    int draw = 0;
    if (rc == 0) {
        neon_clear(1);
        neon_rect(0, 0, 416, 18, 3);
        neon_text(10, 5, 15, "ПЕРО   ЛКМ рисует   ПКМ стирает   Пробел очистка   ВК выход");
        // Белое перекрестие следует за мышью. Рисунок под ним сохраняется.
        neon_cursor(15);
        neon_rect(x - 2, y - 1, 5, 3, col);
        // Один опрос даёт обе координаты и маску кнопок. Запоминаем
        // положение мыши отдельно, чтобы неподвижная мышь не мешала стрелкам.
        while (key != 13) {
            oldx = x;
            oldy = y;
            draw = 0;
            key = neon_key();
            btn = neon_mouse();
            px = neon_mx();
            py = neon_my();
            // При нажатой кнопке перо прыгает к указателю.
            if (btn > 0) {
                x = px;
                y = py;
                col = 6;
                if (btn >= 2) {
                    col = 1;
                }
                // Одно долгое нажатие учитывается только один раз.
                if (btn != oldbtn) {
                    draw = 1;
                    if (count < 32767) {
                        count = count + 1;
                    }
                }
            }
            // Коды стрелок идут от 1 до 4. След остаётся на экране.
            if (key > 0) {
                col = 6;
            }
            if (key == 1) {
                x = x - 3;
            }
            if (key == 2) {
                x = x + 3;
            }
            if (key == 3) {
                y = y - 2;
            }
            if (key == 4) {
                y = y + 2;
            }
            if (key == 32) {
                neon_rect(0, 18, 416, 132, 1);
                col = 6;
            }
            // Ограничиваем точку привязки, чтобы кисть 5 на 3 точки
            // полностью помещалась в рабочей области и не закрывала меню.
            if (x < 2) {
                x = 2;
            }
            if (x > 413) {
                x = 413;
            }
            if (y < 19) {
                y = 19;
            }
            if (y > 148) {
                y = 148;
            }
            // Когда клавиши и кнопки отпущены, кисть оставляет фон в покое.
            if (oldx != x) {
                draw = 1;
            }
            if (oldy != y) {
                draw = 1;
            }
            if (draw == 1) {
                // При движении с зажатой кнопкой соединяем соседние точки.
                if (btn > 0) {
                    if (btn == oldbtn) {
                        neon_line(oldx, oldy, x, y, col);
                    }
                }
                neon_rect(x - 2, y - 1, 5, 3, col);
            }
            oldbtn = btn;
        }
        neon_cursor(-1);
        neon_screen(0);
        neon_print("Перо X = ");
        neon_number(x);
        neon_print("Перо Y = ");
        neon_number(y);
        neon_print("Нажатий мыши = ");
        neon_number(count);
    } else {
        neon_number(rc);
    }
    return 0;
}
