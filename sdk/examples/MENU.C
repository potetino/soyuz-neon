// @ru Меню цветов
// @en Color menu
// @aliases меню цветов
// @info Фокус, меню и временное сворачивание окна
#include "neon.h"
int main(void) {
    int rc = neon_screen(1);
    int id = 0;
    int color = 5;
    if (rc == 0) {
        neon_window("МЕНЮ ЦВЕТОВ");
        // Меню размещается в верхней строке. Перемещение стрелками.
        neon_menu(1, "Цвет");
        neon_menu(2, "Скрыть");
        neon_menu(3, "Выход");
        neon_rect(32, 65, 352, 40, color);
        while (id != 3) {
            id = neon_event();
            if (id == 1) {
                color = 5 + (color - 4) % 10;
                neon_rect(32, 65, 352, 40, color);
            }
            if (id == 2) {
                // Показать диалог на три секунды. Если занято, подождать.
                neon_hide();
                neon_sleep(3);
                while (neon_focus() == 0) {
                    rc = neon_restore();
                    if (rc < 0) {
                        neon_sleep(1);
                    }
                }
            }
        }
        neon_screen(0);
        neon_print("COLOR = ");
        neon_number(color);
    }
    return 0;
}
