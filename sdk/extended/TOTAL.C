// В файле библиотеки нет main. Функцию можно подключать к разным проектам.
#include "TOTAL.H"
int total(const int *values, int count) {
    int result = 0;
    // Обрабатываем ровно count элементов. Данные остаются неизменными.
    while (count-- > 0) result += *values++;
    return result;
}
