// @ru Разряды процессора
// @en Bit operations
// @info Сдвиг, инверсия и обмен байтов на Н1806ВМ2
// @aliases разряды,опыты с битами
// Урок 4. Операнд %0 связывает переменную Си с регистром.
// Поле +r просит прочитать значение до вставки и сохранить результат.
// Номера регистров подставляет компилятор. ОЗУ по произвольным адресам
// этим примерам не требуется. Каждая операция даёт проверяемое число.
#include "neon.h"
int main(void) {
    int x = 3;
    // NOP оставляет данные в регистрах без изменений.
    __asm__ volatile ("nop");
    // Сдвиг влево превращает 3 в 6. Сдвиг вправо снова даёт 3.
    __asm__ volatile ("asl %0" : "+r"(x));
    neon_print("ASL  3 -> ");
    neon_number(x);
    __asm__ volatile ("asr %0" : "+r"(x));
    neon_print("ASR  6 -> ");
    neon_number(x);
    // Прибавим единицу, затем вычтем её. Получим 4 и 3.
    __asm__ volatile ("inc %0" : "+r"(x));
    neon_print("INC  3 -> ");
    neon_number(x);
    __asm__ volatile ("dec %0" : "+r"(x));
    neon_print("DEC  4 -> ");
    neon_number(x);
    // SWAB меняет местами старший и младший байты слова.
    // При перестановке байтов 0003 и 0300 в шестнадцатеричной записи
    // число 3 становится равным 3 * 256, то есть 768.
    __asm__ volatile ("swab %0" : "+r"(x));
    neon_print("SWAB 3 -> ");
    neon_number(x);
    // NEG меняет знак. COM инвертирует каждый бит, что даёт -x-1.
    __asm__ volatile ("neg %0" : "+r"(x));
    neon_print("NEG  768 -> ");
    neon_number(x);
    __asm__ volatile ("com %0" : "+r"(x));
    neon_print("COM -768 -> ");
    neon_number(x);
    // Проверим частное и остаток обычными выражениями Си.
    neon_print("767 / 256 = ");
    neon_number(x / 256);
    neon_print("767 % 256 = ");
    neon_number(x % 256);
    // CLR обнуляет все разряды независимо от прежнего числа.
    __asm__ volatile ("clr %0" : "+r"(x));
    neon_print("CLR -> ");
    neon_number(x);
    return 0;
}
