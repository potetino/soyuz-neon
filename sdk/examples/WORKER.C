// @ru Фоновый счетчик
// @en Background counter
// @aliases фоновый счетчик,счетчик задач
// @info Число активных задач DNX в течение минуты
#include "neon.h"
int main(void) {
    int i = 0;
    int n = 0;
    // Пока счетчик спит, запустите программу SIGNAL.
    // neon_tasks учитывает сам счетчик и другие задачи DNX.
    for (i = 0; i < 30; i++) {
        // Другая задача тоже может печатать. Выводим строку одним вызовом.
        n = neon_tasks();
        if (n == 1) {
            neon_print("Задач DNX = 1\n");
        }
        if (n == 2) {
            neon_print("Задач DNX = 2\n");
        }
        if (n == 3) {
            neon_print("Задач DNX = 3\n");
        }
        if (n == 4) {
            neon_print("Задач DNX = 4\n");
        }
        neon_sleep(2);
    }
    neon_print("Счетчик завершен\n");
    return 0;
}
