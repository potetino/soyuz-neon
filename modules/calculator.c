#include "tools_ui.h"
#include "window.h"

typedef struct { u32 value; u8 negative; } Integer;

static char input[LINE_MAX + 1], expression[LINE_MAX + 1];
static Integer result;
static u8 have_result;
static const char *message;

static const char *skip(const char *s)
{
    while (*s == ' ')
        ++s;
    return s;
}

static u32 limit(u8 negative)
{
    return negative ? 0x80000000UL : 0x7fffffffUL;
}

static u16 parse(const char **rest, Integer *out)
{
    const char *s = skip(*rest);
    u8 negative = *s == '-';
    if (negative || *s == '+')
        ++s;
    u8 base = 10;
    if (*s == '0') {
        u8 prefix = lower(s[1]);
        if (prefix == 'x' || prefix == 'b' || prefix == 'o') {
            base = prefix == 'x' ? 16 : prefix == 'b' ? 2 : 8;
            s += 2;
        }
    }
    const char *start = s;
    u32 value = 0;
    for (;;) {
        u8 c = upper(*s);
        u8 digit = c >= '0' && c <= '9' ? c - '0' :
                   c >= 'A' && c <= 'F' ? c - 'A' + 10 : 255;
        if (digit >= base)
            break;
        if (value > (limit(negative) - digit) / base)
            return DN_FULL;
        value = value * base + digit;
        ++s;
    }
    if (s == start)
        return DN_INVALID;
    *out = (Integer){value, negative && value};
    *rest = skip(s);
    return DN_OK;
}

static u16 add(Integer a, Integer b, Integer *out)
{
    if (a.negative != b.negative) {
        *out = a.value >= b.value ? (Integer){a.value - b.value, a.negative} :
                                     (Integer){b.value - a.value, b.negative};
        return out->value > limit(out->negative) ? DN_FULL : DN_OK;
    }
    u32 max = limit(a.negative);
    if (b.value > max || a.value > max - b.value)
        return DN_FULL;
    *out = (Integer){a.value + b.value, a.negative};
    return DN_OK;
}

static u16 product(Integer a, Integer b, Integer *out)
{
    u8 sign = a.negative != b.negative;
    if (b.value && a.value > limit(sign) / b.value)
        return DN_FULL;
    *out = (Integer){a.value * b.value, sign};
    return DN_OK;
}

static u16 binary(Integer a, const char *op, Integer b, Integer *out)
{
    switch (*op) {
    case '-': b.negative ^= 1; return add(a, b, out);
    case '+': return add(a, b, out);
    case '*': return product(a, b, out);
    case '/':
        if (!b.value)
            return DN_DENIED;
        *out = (Integer){a.value / b.value, a.negative != b.negative};
        return out->value <= limit(out->negative) ? DN_OK : DN_FULL;
    case '%':
        if (!b.value)
            return DN_DENIED;
        *out = (Integer){a.value % b.value, a.negative};
        return DN_OK;
    case '^':
        if (b.negative || b.value > 31)
            return DN_INVALID;
        *out = (Integer){1, 0};
        for (u8 i = 0; i < b.value; ++i) {
            u16 status = product(*out, a, out);
            if (status)
                return status;
        }
        return DN_OK;
    default: return DN_INVALID;
    }
}

static u32 root(u32 n)
{
    u16 left = 0, right = 46341;
    while (right - left > 1) {
        u16 mid = left + (right - left) / 2;
        if ((u32)mid * mid <= n)
            left = mid;
        else
            right = mid;
    }
    return left;
}

static u16 evaluate(const char *line)
{
    char expanded[LINE_MAX+1];
    const char *arg=tool_arg(line,"подсчитай");
    if (!arg) arg=tool_arg(line,"найди");
    if (!arg) arg=tool_arg(line,"посчитай");
    if (!arg) arg=tool_arg(line,"вычисли");
    if (!arg) arg=line;
    const char *square=tool_arg(arg,"квадратный корень из");
    const char *sum=tool_arg(arg,"сложи");
    if (!sum) sum=tool_arg(arg,"сумму");
    if (square || sum) {
        text_copy(expanded,square ? "sqrt " : "",sizeof(expanded));
        const char *tail=square ? square : sum;
        if (text_length(tail)+text_length(expanded)>LINE_MAX) return DN_INVALID;
        text_copy(expanded+text_length(expanded),tail,sizeof(expanded)-text_length(expanded));
        if (sum) {
            char *p=expanded;
            while (*p && *p!=' ') ++p;
            if (!*p || !tool_arg(p+1,"и")) return DN_INVALID;
            p[1]='+';
        }
        line=expanded;
    } else if (tool_arg(arg,"корень из")) line=arg;
    const char *expr = tool_arg(line, "посчитай");
    if (!expr)
        expr = tool_arg(line, "calculate");
    if (!expr) {
        const char *start = skip(line);
        if ((*start < '0' || *start > '9') && *start != '-' && *start != '+' &&
            !tool_arg(start, "sqrt") && !tool_arg(start, "корень из"))
            return DN_UNHANDLED;
        expr = line;
    }
    const char *s = tool_arg(expr, "sqrt");
    if (!s) s = tool_arg(expr, "корень из");
    u8 square_root = s != 0;
    if (!s)
        s = expr;
    Integer a, computed;
    u16 status = parse(&s, &a);
    if (status)
        return status;
    if (square_root) {
        if (*s || a.negative)
            return DN_INVALID;
        computed = (Integer){root(a.value), 0};
    } else if (*s) {
        const char *op = s++;
        Integer b;
        status = parse(&s, &b);
        if (status || *s)
            return status ? status : DN_INVALID;
        status = binary(a, op, b, &computed);
        if (status)
            return status;
    } else
        computed = a;
    result = computed;
    if (!result.value)
        result.negative = 0;
    if (square_root) {
        const char *number = tool_arg(expr, "sqrt");
        if (!number) number = tool_arg(expr, "корень из");
        text_copy(expression, " Корень из ", sizeof(expression));
        text_copy(expression + 11, number, sizeof(expression) - 11);
    } else
        text_copy(expression, expr, sizeof(expression));
    have_result = 1;
    return DN_BUSY;
}

static void show(u8 row, const char *prefix, u8 base)
{
    char line[WINDOW_INSIDE + 1], reverse[32];
    text_copy(line, prefix, sizeof(line));
    char *out = line + text_length(line);
    if (result.negative)
        *out++ = '-';
    u32 value = result.value;
    u8 n = 0;
    do {
        reverse[n++] = "0123456789ABCDEF"[value % base];
        value /= base;
    } while (value);
    while (n)
        *out++ = reverse[--n];
    *out = 0;
    window_row(row, line, UI_REPLY, -1);
}

static u16 command(const char *line)
{
    u16 status = evaluate(line);
    if (status == DN_UNHANDLED)
        return status;
    message = status == DN_FULL ? "Переполнение 32-битного числа." :
              status == DN_DENIED ? "Деление на ноль." :
              status == DN_INVALID ? "Проверьте запись выражения." : 0;
    return DN_BUSY;
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case WIN_OPEN:
        have_result = 0;
        input[0] = expression[0] = 0;
        message = 0;
        return DN_OK;
    case WIN_DRAW:
        section(2, " ВЫРАЖЕНИЕ              |   ЦЕЛЫЕ ЧИСЛА");
        window_row(4, *expression ? expression : " Введите пример в строке команд", UI_QUESTION, -1);
        section(7, " СИСТЕМА СЧИСЛЕНИЯ      |   РЕЗУЛЬТАТ");
        if (have_result) {
            show(9,  " Десятичная             |   ", 10);
            show(10, " Шестнадцатеричная      |   ", 16);
            show(11, " Восьмеричная           |   ", 8);
            show(12, " Двоичная               |   ", 2);
        }
        section(15, " ПРИМЕРЫ                |   ДЕЙСТВИЯ");
        window_row(17, " 12 * 3     42 / 7     17 % 5     2 ^ 10     Корень из 144", UI_REPLY, -1);
        window_row(18, " 0xFF       0o77       0b1101     15 + 27    80 - 12", UI_REPLY, -1);
        section(22, " Диапазон               |   -2147483648 ... 2147483647");
        window_row(WINDOW_MESSAGE, message ? message : "", UI_QUESTION, -1);
        window_row(WINDOW_ACTIONS, input, UI_COMMAND, *input ? (i16)text_length(input) : -1);
        return DN_OK;
    case WIN_APP_LINE: return command(((const WindowLine *)arg)->line);
    case WIN_EVENT: {
        u8 key = ((const WindowEvent *)arg)->key;
        if (!key)
            return DN_OK;
        if (key == KEY_ESCAPE)
            return DN_DONE;
        if (key == KEY_ENTER && *input) {
            u16 status = command(input);
            input[0] = 0;
            return status == DN_UNHANDLED ? DN_INVALID : status;
        }
        u16 n = text_length(input);
        if (key == KEY_BACKSPACE && n)
            input[n - 1] = 0;
        else if (key >= ' ' && n < LINE_MAX) {
            input[n] = key;
            input[n + 1] = 0;
        }
        return DN_BUSY;
    }
    default: return DN_OK;
    }
}
