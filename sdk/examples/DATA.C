// @ru Набор чисел
// @en Data sample
// @aliases набор чисел,опыт с массивом
// @info Массив, структура и указатели
#include "neon.h"
#include "NUMBERS.H"
#define COUNT 5
// Два поля лежат рядом. Запишем число отсчётов и их сумму.
struct Result { int count; int sum; };
int main(void) {
    struct Result r;
    int data[COUNT];
    // Указатель p хранит адрес начала массива.
    int *p = data;
    short total = 0;
    // Изменение *out меняет total.
    short *out = &total;
    r.count = COUNT;
    for (int i = 0; i < r.count; i++) {
        // Ограничиваем каждый квадрат диапазоном от 1 до 10.
        p[i] = clip(i * i, 1, 10);
        *out = total + data[i];
    }
    r.sum = total;
    // 1 + 1 + 4 + 9 + 10 = 25.
    neon_print("DATA = ");
    neon_number(r.sum);
    return 0;
}
