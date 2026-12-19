#include "lexicon.h"
#include "volume2.h"
#include "abi.h"

#include "wordbank_impl.h"

#define LEX_PACKED 2
#define LEX_ALIGNED 3
#define LEX_SPLIT 4

static LexTable *words;
static u16 lemma_count;
static u8 split;

static const char *check_table(u16 size, u16 bank, LexTable *forms)
{
    u16 base = forms ? forms->offset : 0;
    u16 header[5];
    if (size < sizeof(header)) return "Заголовок";
    lex_fetch(bank, base, header, sizeof(header));
    u8 lemma_table = !forms;
    if (header[0] != 0x4e44 || header[1] != (lemma_table ? 0x4d4c : 0x584c))
        return "Заголовок";
    u16 version = header[2];
    u8 extra = version == LEX_SPLIT && forms == &words[0];
    u8 aligned = version == LEX_ALIGNED || extra;
    if (lemma_table ? version != 1 : version != LEX_PACKED && !aligned)
        return "Версия";
    u16 count = header[3];
    if (!count || count > 900 || 10 + 2 * count >= size)
        return "Число записей";
    if (header[4] != 10 + 2 * count)
        return "Индекс";

    /* Two sequential streams. The index overlaps by one offset at each
       boundary. Fetch only checked, kernel-stack-backed slices of UR6. */
    u16 offsets[33], end = 0, begin = 0;
    u16 buffer[128];
    u8 previous[WORD_CAP], prev_length = 0;
    for (u16 i = 0; i < count; ++i) {
        u16 slot = i & 31;
        if (!slot) {
            u16 n = count - i;
            if (n > 32) n = 32;
            lex_fetch(bank, base + 8 + 2*i, offsets, 2*(n+1));
        }
        u16 a = offsets[slot], b = offsets[slot+1];
        clock_sample();
        if (b > size || a >= b || b - a < 4 || b - a > WORD_CAP + 3 ||
            (aligned && (a & 1)) || (i + 1 == count && b != size))
            return "Смещение";
        if (b > end) {
            u16 n = size - a;
            if (n > sizeof(buffer)) n = sizeof(buffer);
            lex_fetch(bank, base + a, buffer, n);
            begin = a;
            end = a + n;
        }
        const u8 *word = (const u8 *)buffer + (a - begin);
        u8 length = word[2];
        u16 record = length + 3u;
        if (aligned)
            record = (record + 1u) & ~1u;
        if (!length || length >= WORD_CAP || b - a != record)
            return "Длина записи";
        if (lemma_table) {
            if (!word[0] || word[0] > SYMBOL_END || !word[1] || word[1] > 9)
                return "Код леммы";
        } else {
            if (lemma_id(word, aligned) >= lemma_count)
                return "Номер леммы";
            if (prev_length && form_order(previous, prev_length, word + 3, length) >= 0)
                return "Порядок форм";
            memcpy(previous, word + 3, length);
            prev_length = length;
        }
    }
    if (lemma_table)
        lemma_count = count;
    else {
        forms->aligned = aligned;
        forms->count = count;
        if (forms == &words[0])
            split = extra;
    }
    return 0;
}

/* Only during synchronous boot, before writers and the mailbox self-test.
   DNFS has already checked both directory copies and the extent bounds.
   Keep its verified location just for this read, never across a yield.
   fs_lookup retains the compatible alternate names and root lookup. */
static u16 read_table(const FileRef *file, u16 bank, u16 offset)
{
    u16 length = file->file.length;
    if (offset >= BANK_BYTES || !length || length > BANK_BYTES - offset)
        return DN_FORMAT;
    VolumeRequest info = {.id = file->file.id};
    u16 status = volume_call(V2_LOCATE, &info);
    if (status) return status;
    if (info.serial != file->serial || info.parent != file->file.parent ||
        info.kind != V2_FILE || info.bytes != length || info.crc != file->file.crc ||
        !text_equal(info.name, file->file.name))
        return DN_STALE;
    u32 sector = V2_BASE + info.offset;
    u16 crc = CRC_START;
    Block *buffer = &abi_mailbox.buffer;
    while (length) {
        u16 n = length > SECTOR_BYTES ? SECTOR_BYTES : length;
        status = ide_read_lba(sector++, buffer);
        if (status) return status;
        crc = crc16(crc, buffer, n);
        lex_stage(bank, offset, buffer, n);
        offset += n;
        length -= n;
    }
    return crc == info.crc ? DN_OK : DN_CRC;
}

static u16 load_table(const char *name, u16 bank, LexTable *forms, u16 *used)
{
    FileRef file;
    const char *error = 0;
    u16 status = fs_lookup(PRIMARY, name, &file);
    const char *actual = status ? name : file.file.name;
    if (!status) {
        u16 offset = forms ? forms->offset : 0;
        status = read_table(&file, bank, offset);
        if (!status) {
            error = check_table(file.file.length, bank, forms);
            if (error)
                status = DN_FORMAT;
            else if (used)
                *used = (file.file.length + 1) & ~1u;
        }
    }
    ui_operation("ДАННЫЕ", actual, status);
    if (error)
        ui_operation("СЛОВАРЬ", error, DN_FORMAT);
    return status;
}

u16 module_main(u16 op, void *arg)
{
    if (op) return wordbank(op,arg);
    Lexicon *lex = arg;
    words = lex->words;
    u8 *rule_bytes = lex->rule_bytes;
    FileRef file;
    u16 error = load_table("LEMMA.DAT", LEMMA_BANK, 0, &words[1].offset);
    if (!error)
        error = load_table("LEX.DAT", LEX_BANK, &words[0], 0);
    if (!error && split)
        error = load_table("FORMS.DAT", LEMMA_BANK, &words[1], 0);
    if (!error)
        error = fs_lookup(PRIMARY, "RULE.DAT", &file);
    if (!error)
        error = fs_load(&file, rule_bytes, sizeof(lex->rule_bytes));
    if (!error) {
        if (file.file.length < 5 || memcmp(rule_bytes, "DNRU\1", 5) ||
            (file.file.length - 5) % sizeof(Rule))
            error = DN_FORMAT;
        else {
            lex->rules_count = (file.file.length - 5) / sizeof(Rule);
            const Rule *rules = (const void *)(rule_bytes + 5);
            for (u16 i = 0; i < lex->rules_count; ++i) {
                if (rules[i].act > ACTION_END || rules[i].topic <= ACTION_END ||
                    rules[i].topic > SYMBOL_END || !rules[i].result || rules[i].result > ACTION_END)
                    error = DN_FORMAT;
            }
        }
    }
    if (error)
        words[0].count = words[1].count = lex->rules_count = 0;
    else
        ui_operation("ДАННЫЕ", file.file.name, DN_OK);
    return error;
}
