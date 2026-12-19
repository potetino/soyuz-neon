#include "core.h"
#include "tools_ui.h"
#include "window.h"

#define WIDTH 34
#define HEIGHT 17
#define CELLS (WIDTH * HEIGHT)
#define BOARD_X ((WINDOW_INSIDE - WIDTH - 2) / 2)
#define BOARD_Y 4

enum Direction { EAST, SOUTH, WEST, NORTH };
enum GameState { WAITING, RUNNING, LOST, WON, PAUSED };

static u16 body[CELLS], head, length, food, ticks, random;
static u8 direction, requested, state, steps;

static u16 advance(u16 i)
{
    return i == CELLS - 1 ? 0 : i + 1;
}

static u8 contains(u16 position, u16 count)
{
    u16 j = head;
    while (count--) {
        if (body[j] == position)
            return 1;
        j = advance(j);
    }
    return 0;
}

static void place_food(void)
{
    random = random * 25173u + 13849u;
    u16 position = random % CELLS;
    while (contains(position, length))
        position = advance(position);
    food = position;
}

static void restart(void)
{
    head = 0;
    body[0] = WIDTH * (HEIGHT / 2) + WIDTH / 2;
    body[1] = body[0] - 1;
    body[2] = body[0] - 2;
    length = 3;
    direction = requested = EAST;
    state = WAITING;
    steps = 0;
    ticks = clock_quarters;
    random = ticks ^ 0xa341;
    place_food();
}

static void move(void)
{
    u16 pos = body[head];
    direction = requested;
    u16 x = pos % WIDTH, y = pos / WIDTH;
    if ((direction == EAST && ++x == WIDTH) ||
        (direction == WEST && x-- == 0) ||
        (direction == SOUTH && ++y == HEIGHT) ||
        (direction == NORTH && y-- == 0)) {
        state = LOST;
        return;
    }
    pos = y * WIDTH + x;
    u8 grows = pos == food;
    if (contains(pos, length - !grows)) {
        state = LOST;
        return;
    }
    head = head ? head - 1 : CELLS - 1;
    body[head] = pos;
    if (grows) {
        if (++length == CELLS) {
            state = WON;
            return;
        }
        place_food();
    }
}

static void draw(void)
{
    char label[] = "Съедено: 000   ";
    u16 score = length - 3;
    label[9] = '0' + score / 100;
    label[10] = '0' + score / 10 % 10;
    label[11] = '0' + score % 10;
    window_row(2, label, UI_COMMAND, -1);
    char board[HEIGHT][WIDTH];
    memset(board, ' ', sizeof(board));
    if (state != WON)
        board[food / WIDTH][food % WIDTH] = '*';
    for (u16 i = 0, j = head; i < length; ++i, j = advance(j))
        board[body[j] / WIDTH][body[j] % WIDTH] = i ? '■' : 'O';
    char line[WINDOW_INSIDE + 1];
    memset(line, ' ', WINDOW_INSIDE);
    line[WINDOW_INSIDE] = 0;
    line[BOARD_X] = line[BOARD_X + WIDTH + 1] = '+';
    memset(line + BOARD_X + 1, '-', WIDTH);
    window_row(BOARD_Y - 1, line, UI_REPLY, -1);
    window_row(BOARD_Y + HEIGHT, line, UI_REPLY, -1);
    line[BOARD_X] = line[BOARD_X + WIDTH + 1] = '|';
    for (u8 row = 0; row < HEIGHT; ++row) {
        memcpy(line + BOARD_X + 1, board[row], WIDTH);
        window_row(BOARD_Y + row, line, UI_REPLY, -1);
    }
    const char *tip = state == LOST ? "Столкновение. ВК или [Старт] для новой игры." :
        state == WON ? "Поле заполнено. ВК или [Старт] для новой игры." :
        state == WAITING ? "Собирайте звёздочки и избегайте стен." :
        state == PAUSED ? "Жду направление." : "Игра идёт.";
    window_row(22, tip, UI_REPLY, -1);
    window_row(WINDOW_ACTIONS, window_active == WIN_MANUAL ?
               "[Старт]   [<]  [^]  [v]  [>]    АР2: выход" :
               "Начни игру | Вправо 3 | Вверх 2 | Закрой программу", UI_COMMAND, -1);
}

static u16 event(const WindowEvent *e)
{
    u8 key = e->key;
    if (key == KEY_ESCAPE)
        return DN_DONE;
    if ((e->button & 040) && e->row == WINDOW_ACTIONS) {
        if (e->col < 9)
            key = KEY_ENTER;
        else if (e->col < 15)
            key = KEY_LEFT;
        else if (e->col < 20)
            key = KEY_UP;
        else if (e->col < 25)
            key = KEY_DOWN;
        else if (e->col < 30)
            key = KEY_RIGHT;
    }
    if (key == KEY_ENTER) {
        restart();
        state = RUNNING;
        return DN_BUSY;
    }
    if (key >= KEY_LEFT && key <= KEY_DOWN) {
        static const u8 directions[] = {WEST, EAST, NORTH, SOUTH};
        u8 next = directions[key - KEY_LEFT];
        if (next != (direction ^ 2))
            requested = next;
        steps = 0;
        if (state == WAITING || state == PAUSED) {
            state = RUNNING;
            ticks = clock_quarters;
            return DN_BUSY;
        }
    }
    if (state == RUNNING && ticks != clock_quarters) {
        ticks = clock_quarters;
        move();
        if (steps && !--steps && state == RUNNING)
            state = PAUSED;
        return DN_BUSY;
    }
    return DN_OK;
}

static u16 line(const WindowLine *request)
{
    const char *text = request->line;
    if (tool_word(text, "начни игру") || tool_word(text, "новая игра")) {
        restart();
        state = PAUSED;
        return DN_BUSY;
    }
    if (tool_word(text, "пауза")) {
        if (state == RUNNING)
            state = PAUSED;
        steps = 0;
        return DN_BUSY;
    }
    const char *rest = tool_arg(text, "поверни");
    if (!rest)
        rest = tool_arg(text, "двигайся");
    if (rest)
        text = rest;
    const char *arg;
    u8 next;
    if ((arg = tool_arg(text, "вправо")))
        next = EAST;
    else if ((arg = tool_arg(text, "вниз")))
        next = SOUTH;
    else if ((arg = tool_arg(text, "влево")))
        next = WEST;
    else if ((arg = tool_arg(text, "вверх")))
        next = NORTH;
    else
        return DN_UNHANDLED;
    if (state == LOST || state == WON)
        return DN_DENIED;
    if (next == (direction ^ 2))
        return DN_INVALID;
    rest = tool_arg(arg, "на");
    if (rest)
        arg = rest;
    u16 count = 0;
    while (*arg >= '0' && *arg <= '9' && count < WIDTH)
        count = count * 10 + *arg++ - '0';
    if (*arg || count > WIDTH)
        return DN_INVALID;
    requested = next;
    steps = count ? count : 1;
    state = RUNNING;
    ticks = clock_quarters;
    return DN_BUSY;
}

u16 module_main(u16 op, void *arg)
{
    switch (op) {
    case WIN_OPEN: restart(); break;
    case WIN_DRAW: draw(); break;
    case WIN_EVENT: return event(arg);
    case WIN_APP_LINE: return line(arg);
    }
    return DN_OK;
}
