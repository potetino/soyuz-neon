// @ru Сумма массива
// @aliases сумма массива,проверка массива
// Только PDP-11 GCC. Этот исходник использует возможности за пределами NCC.
#include "neon.h"
// Ненулевые начальные значения находятся в сегменте данных.
static volatile int items[4] = { 1, 2, 3, 4 };
// Начальное значение статической переменной равно нулю.
static volatile int result;
// Собственная функция получает указатель и число элементов.
// Запрещаем встраивание, чтобы проверить вызов и возврат через стек.
static int __attribute__((noinline)) sum(volatile int *p, int count) {
    int value = 0;
    for (int i = 0; i < count; ++i) {
        value += p[i];
        neon_yield();
    }
    // Удваиваем сумму одной инструкцией процессора.
    __asm__ volatile ("asl %0" : "+r"(value));
    return value;
}
int main(void) {
    neon_print("INIT = ");
    neon_number(result);
    result = sum(items, 4);
    neon_print("SUM x 2 = ");
    neon_number(result);
    return 0;
}
