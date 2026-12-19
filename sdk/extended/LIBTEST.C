// @ru Основы библиотеки
// @en Library check
// @aliases проверка библиотеки
// @info Строки и копирование памяти
#include "neon.h"
#include "neonlib.h"
// static оставляет место для переменных в стеке приложения.
static char buf[12];
int main(void) {
    int count = 0;
    // Включаем нулевой байт в длину копирования.
    memset(buf, '!', sizeof buf);
    memcpy(buf, "  -123", 7);
    if (strlen(buf)==6 && buf[7]=='!') ++count;
    if (abs(atoi(buf))==123 && isspace(buf[0])) ++count;
    // Сдвигаем строку вправо с перекрытием источника и назначения.
    memmove(buf+1,buf,7);
    if (!strcmp(buf+1,"  -123")) ++count;
    // Возвращаем на место и сравниваем семь байтов.
    memmove(buf,buf+1,7);
    if (!memcmp(buf,"  -123",7)) ++count;
    if (toupper('b')=='B' && tolower('N')=='n' && isdigit(buf[3])) ++count;
    neon_print("LIBTEST = ");
    neon_number(count);
    return count!=5;
}
