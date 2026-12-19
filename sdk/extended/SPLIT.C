// @ru Сборка из частей
// @en Split example
// @aliases сумма чисел
// @info Две единицы трансляции GNU C
// Подключаем объявления. Вторая часть собирается ключом --unit.
#include "neon.h"
#include "TOTAL.H"
int main(void) {
    const int a[] = { 2, 4, 6, 8 };
    // sizeof даёт длину массива в байтах. Делим на размер элемента.
    neon_print("SPLIT = ");
    neon_number(total(a, sizeof(a) / sizeof(a[0])));
    return 0;
}
