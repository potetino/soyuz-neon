#include "argon_net.h"
#include "desk.h"
#include "panel.h"
#include "native.h"
#include "abi.h"
#include "calendar.h"
#include "expansion.h"
#include "v2_file.h"
#include "tools_ui.h"
#include "window.h"

/* NET v2 on XTX/XRX. Only one framed operation owns the channel. */
#define XSTAT ARGON_PORT(14)
#define XRX ARGON_PORT(15)
enum { NET_OPEN = 2, NET_SEND = 3, NET_CLOSE = 4, NET_TIME = 6 };
enum { IDLE, HELLO, REQUEST, ACK, OPENING, STREAM, SENDING, WAIT_TIME };
static u8 phase, socket_id, receiving, writer, closed, request_size, request[67], catalog;
static u8 sector[SECTOR_BYTES] __attribute__((aligned(2)));
static u8 frame[517];
static u16 at, deadline, file_id, expected_crc, crc;
static u32 size, done;
static const char *notice;
static char result[WINDOW_INSIDE + 1];

static void clock_notice(const char *source)
{
    char date[] = "2000-00-00   UTC+00";
    date_text(date);
    if (network_zone < 0) date[16] = '-';
    two(date + 17, network_zone < 0 ? -network_zone : network_zone);
    text_copy(result, source, sizeof(result));
    text_copy(result + text_length(source), date, sizeof(date));
    notice = result;
}

static inline void emit_byte(u8 b)
{
    __asm__ volatile ("movb %0,*%1" :: "r"((u16)b), "i"(SHARED_SLOT + 2 * 14) : "memory");
}

static void send(u8 cmd, const u8 *bytes, u8 n)
{
    emit_byte(1);
    emit_byte(cmd);
    emit_byte(n + (cmd == NET_SEND));
    emit_byte(0);
    if (cmd == NET_SEND) emit_byte(socket_id);
    for (u8 i = 0; i < n; ++i) {
        emit_byte(bytes[i]);
        if (!(i & 63)) keyboard_sample();
    }
}

static void finish(u16 status)
{
    if (writer) volume_call(V2_CANCEL, 0);
    if (socket_id < 4) {
        if (XSTAT & 010) XRX = 1;
        for (u16 tries = 4096; tries; --tries) {
            if (XSTAT & 2) {
                send(0100 | NET_CLOSE, &socket_id, 1);
                break;
            }
            if (!(tries & 63)) keyboard_sample();
        }
    }
    writer = phase = 0;
    if (status == DN_TIMEOUT) notice = "Сеть не ответила вовремя.";
    else if (status == DN_CANCELLED) notice = "Обмен отменён.";
    else if (status == DN_UNSUPPORTED) notice = "Служба NET недоступна.";
    else if (status == DN_CRC) notice = "Ошибка CRC исходного файла.";
    else if (status == DN_FORMAT) notice = "Ошибка размера файла или ответа NET.";
    else if (status != DN_DONE) notice = "Ошибка сети или диска. Обмен прерван.";
}

/* TCP payload is the file itself, without headers or text conversion.
   Like nc -r, require an exact byte count in addition to a clean EOF. */
static u16 receive(const u8 *p, u16 n)
{
    if (!receiving || n > size - done) return DN_FORMAT;
    while (n) {
        u16 offset = (u16)done & 511;
        u16 take = SECTOR_BYTES - offset;
        if (take > n) take = n;
        memcpy(sector + offset, p, take);
        done += take;
        p += take;
        n -= take;
        if (offset + take == SECTOR_BYTES || done == size) {
            VolumeRequest r = {.count = offset + take, .buffer = abi_mailbox.buffer.bytes};
            memcpy(r.buffer, sector, r.count);
            u16 status = volume_call(V2_WRITE, &r);
            if (status) return status;
        }
    }
    return DN_OK;
}

/* NCAT1: 24-byte records, little-endian words even for the split 32-bit
   length. Only the names and metadata of active DNFS entries leave the CF.
   The record with id zero carries the CRC of all preceding records. */
typedef struct {
    u16 id, parent, low, high, kind;
    char name[NAME_CAP];
} CatalogEntry;
_Static_assert(sizeof(CatalogEntry) == 24, "NCAT1 record size");

static u16 list_batch(void)
{
    VolumeRequest r = {.id = file_id};
    u8 n = 0;
    /* Reuse the existing sector buffer, never pass its UR6 address to V2. */
    do {
        CatalogEntry *entry = (void *)(sector + n);
        memset(entry, 0, sizeof(*entry));
        n += sizeof(*entry);
        u16 status = volume_call(V2_SCAN, &r);
        if (status == DN_MISSING) {
            entry->parent = crc;
            text_copy(entry->name, "NCAT1", NAME_CAP);
            done = size;
            break;
        }
        if (status) return status;
        file_id = entry->id = r.id;
        entry->parent = r.parent;
        entry->low = r.bytes;
        entry->high = r.bytes >> 16;
        entry->kind = r.kind;
        text_copy(entry->name, r.name, NAME_CAP);
        crc = crc16(crc, entry, sizeof(*entry));
    } while (n < 240);
    send(NET_SEND, sector, n);
    phase = SENDING;
    return DN_OK;
}

static u16 transmit(void)
{
    u16 off = (u16)done & 511;
    u16 n = SECTOR_BYTES - off;
    if (n > size - done) n = size - done;
    if (!off) {
        VolumeRequest r = {.id = file_id, .offset = done, .count = n,
                           .buffer = abi_mailbox.buffer.bytes};
        u16 status = volume_call(V2_READ, &r);
        if (status || r.count != n) return DN_IO;
        memcpy(sector, r.buffer, n);
        crc = crc16(crc, sector, n);
        if (size - done == n && crc != expected_crc) return DN_CRC;
    }
    if (n > 240) n = 240;
    send(NET_SEND, sector + off, n);
    done += n;
    phase = SENDING;
    return DN_OK;
}

static u16 dispatch(u16 n)
{
    u8 cmd = frame[1], *data = frame + 4;
    if (phase == HELLO && !frame[0] && cmd == 0300 && n >= 7) {
        if (data[0] != 1 || n != 7U + 2U * data[6]) return DN_FORMAT;
        u16 i = 7;
        while (i < n && data[i] != 1) i += 2;
        if (i == n || data[i+1] < 2) return DN_UNSUPPORTED;
        phase = REQUEST;
    } else if (frame[0] != 1) {
        if (frame[0]==2 && cmd==0301) play_ended=1;
        return DN_OK;
    } else if (phase == ACK && cmd == (0200 | request[0])) {
        if (!n || data[0]) return n && data[0] == 1 ? DN_UNSUPPORTED : DN_IO;
        if (request[0] == NET_TIME) phase = WAIT_TIME;
        else {
            if (n != 2 || data[1] >= 4) return DN_FORMAT;
            socket_id = data[1];
            phase = OPENING;
        }
    } else if (phase == WAIT_TIME && cmd == 0306) {
        if (n != 5 || data[0]) return DN_IO;
        /* NET is little endian even across words; PDP-11 C longs are not. */
        u32 seconds = data[1] | ((u16)data[2] << 8) |
                      ((u32)data[3] << 16) | ((u32)data[4] << 24);
        if (net_clock(TIME_UNIX, &seconds)) return DN_FORMAT;
        clock_notice("Дата и время установлены по SNTP. ");
        return DN_DONE;
    } else if (phase == SENDING && cmd == 0203) {
        if (!n || data[0]) return DN_IO;
        if (closed) {
            notice = catalog ? "Каталог отправлен." : "Файл отправлен. Проверьте запись на приёмнике.";
            return DN_DONE;
        }
        phase = STREAM;
    } else if (socket_id < 4 && n && data[0] == socket_id) {
        if (cmd == 0302 && phase == OPENING) phase = STREAM;
        else if (cmd == 0303 && phase == STREAM) {
            deadline = clock_seconds + 30;
            return receive(data + 1, n - 1);
        } else if (cmd == 0304) {
            socket_id = 255;
            if (n != 2 || data[1]) return DN_IO;
            /* Events may precede the reply to the last SEND. */
            if (done != size) return DN_FORMAT;
            if (phase == SENDING) {
                closed = 1;
                return DN_OK;
            }
            if (phase != STREAM) return DN_FORMAT;
            if (receiving) {
                u16 status = volume_call(V2_PUBLISH, 0);
                if (status) return status;
                writer = 0;
            }
            notice = receiving ? result :
                     catalog ? "Каталог отправлен." : "Файл отправлен. Проверьте запись на приёмнике.";
            return DN_DONE;
        } else return DN_FORMAT;
    } else return DN_OK;
    deadline = clock_seconds + 30;
    return DN_OK;
}

static u16 poll(void)
{
    for (u16 i = 0; i < 260 && (XSTAT & 1); ++i) {
        frame[at++] = XRX;
        if (!(i & 63)) keyboard_sample();
        if (at < 4) continue;
        u16 n = frame[2] | ((u16)frame[3] << 8);
        if (n > sizeof(frame) - 4) return DN_FORMAT;
        if (at == n + 4) {
            at = 0;
            u16 status = dispatch(n);
            if (status) return status;
        }
    }
    if (XSTAT & 010) return DN_IO;
    if ((i16)(clock_seconds - deadline) >= 0) return DN_TIMEOUT;
    if (XSTAT & 2) {
        if (phase == REQUEST) {
            send(request[0], request + 1, request_size);
            phase = ACK;
        } else if (phase == STREAM && !receiving && done < size)
            return catalog ? list_batch() : transmit();
    }
    return DN_OK;
}

static const char *decimal(const char *s, u32 *out)
{
    if (*s < '0' || *s > '9') return 0;
    u32 n = 0;
    do {
        u8 digit = *s++ - '0';
        if (n > 429496729UL || (n == 429496729UL && digit > 5)) return 0;
        n = n * 10 + digit;
    } while (*s >= '0' && *s <= '9');
    if (*s && *s != ' ') return 0;
    while (*s == ' ') ++s;
    *out = n;
    return s;
}

static u16 prepare_file(const char *s)
{
    u32 port;
    if (*s != ':' || !(s = decimal(s + 1, &port)) || !port || port > 65535UL)
        return DN_INVALID;
    request[1] = 0;
    request[2] = port;
    request[3] = port >> 8;
    VolumeRequest r = {0};
    u16 status = volume_call(V2_MOUNT, 0);
    if (status) return status;
    if (catalog) {
        if (*s) return DN_INVALID;
        file_id = 0;
        crc = CRC_START;
        size = 1; /* Stream until the terminal record, without a second scan. */
        return DN_OK;
    }
    char name[NAME_CAP];
    u16 parent = 0;
    if (!receiving && *s == '/') {
        ++s;
        for (;;) {
            u8 i = 0;
            while (s[i] && s[i] != '/' && i < NAME_CAP-1) {
                name[i] = upper(s[i]);
                ++i;
            }
            if (s[i] != '/') break;
            name[i] = 0;
            if (!fs_name(name)) return DN_INVALID;
            status = v2_named(parent, name, V2_FIND, &r);
            if (status) return status;
            if (r.kind != V2_DIRECTORY) return DN_INVALID;
            parent = r.id;
            s += i + 1;
        }
    } else {
        status = v2_named(0, "NET", V2_FIND, &r);
        if (!status && r.kind == V2_DIRECTORY)
            status = v2_named(r.id, "SHARE", V2_FIND, &r);
        if (status) return status;
        if (r.kind != V2_DIRECTORY) return DN_INVALID;
        parent = r.id;
    }
    const char *raw=s;
    s = tool_name(s, name);
    if (receiving && !s) goto suggest;
    if (!s) return DN_INVALID;
    if (receiving) {
        s = decimal(s, &size);
        if (!s || *s) goto suggest;
        r.flags = 0;
        r.bytes = size;
        status = v2_named(parent, name, V2_BEGIN, &r);
        if (status==DN_EXISTS) {
suggest: ;
            Incoming in={raw,name,parent};
            status=module_call(MOD_DESK,DESK_NAME,&in);
            if (status) return status;
            text_copy(result,"Повторите с именем ",sizeof(result));
            text_copy(result+text_length(result),name,NAME_CAP);
            notice=result;
            return DN_BUSY;
        }
        if (!status) {
            text_copy(result,"Файл принят в NET/SHARE. ",sizeof(result));
            text_copy(result+text_length(result),name,NAME_CAP);
        }
        writer = !status;
    } else {
        if (*s) return DN_INVALID;
        status = v2_named(parent, name, V2_FIND, &r);
        if (status) return status;
        if (r.kind != V2_FILE) return DN_INVALID;
        file_id = r.id;
        size = r.bytes;
        expected_crc = r.crc;
        crc = CRC_START;
        if (!size && crc != expected_crc) return DN_CRC;
    }
    return status;
}

static u16 start(NetCommand *command)
{
    const char *s = command->line;
    if (phase) {
        if (tool_word(s, "отмена") || tool_word(s, "cancel")) finish(DN_CANCELLED);
        return DN_BUSY;
    }
    notice = 0;
    const char *arg = tool_arg(s, "пояс");
    if (arg) {
        u16 status = net_clock(TIME_ZONE, (void *)arg);
        if (status) return status;
        notice = "Пояс задан. Запросите время заново.";
        return DN_BUSY;
    }
    arg = tool_arg(s, "время по сети");
    catalog = 0;
    request[0] = NET_TIME;
    if (!arg) {
        request[0] = NET_OPEN;
        arg = tool_arg(s, "прими файл");
        receiving = !!arg;
        if (!arg) arg = tool_arg(s, "отправь файл");
        if (!arg) {
            arg = tool_arg(s, "каталог");
            /* A network listing requires host:port, never intercept a local folder. */
            if (arg) {
                const char *c = arg;
                while (*c && *c != ':' && *c != '/') ++c;
                if (*c != ':' || c[1] == '/') return DN_UNHANDLED;
            }
            catalog = 1;
        }
        if (!arg) return DN_UNHANDLED;
    }
    if (CONTEXT_COUNT>=4) return DN_FULL;
    if (command->playing) {
        notice = "Дождитесь окончания загрузки музыки.";
        return DN_BUSY;
    }
    if (!(ARGON_PORT(10) & 010)) return DN_UNSUPPORTED;
    request_size = request[0] == NET_TIME ? 0 : 3;
    while (*arg && *arg != ':') {
        u8 c = lower(*arg++);
        if (request_size == (request[0] == NET_TIME ? 63 : 66) ||
            !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.'))
            return DN_INVALID;
        request[++request_size] = c;
    }
    if (request[0] == NET_OPEN) {
        if (request_size == 3) return DN_INVALID;
        u16 status = prepare_file(arg);
        if (status) return status;
        notice = catalog ? "Отправка каталога IDE/CF." :
                 receiving ? "Приём в NET/SHARE. Отмена - прервать." :
                             "Отправка файла. Отмена - прервать.";
    } else {
        if (*arg) return DN_INVALID;
        notice = "Запрос времени по SNTP...";
    }
    if (!panel.playing) XRX = 1;
    socket_id = 255;
    closed = 0;
    done = at = 0;
    phase = panel.playing ? REQUEST : HELLO;
    deadline = clock_seconds + 5;
    return DN_BUSY;
}

u16 module_main(u16 op, void *arg)
{
    if (op == NET_HOST) {
        u16 status = net_clock(TIME_HOST, arg);
        if (!status) clock_notice("Дата и время получены с ЭВМ. ");
        return status;
    }
    if (op == NET_LINE) {
        NetCommand *command = arg;
        u16 status = start(command);
        command->active = !!phase;
        return status;
    }
    if (op == NET_DRAW) {
        if (notice) {
            char line[WINDOW_INSIDE+1] = " ";
            text_copy(line+1, notice, WINDOW_INSIDE);
            window_row(18, line, UI_REPLY, -1);
        }
    } else if (phase) {
        u16 status = op == NET_CANCEL ? DN_CANCELLED : poll();
        if (status) {
            finish(status);
            return DN_DONE;
        }
    }
    return DN_OK;
}
