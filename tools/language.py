"""Compile normalized CP866 lexical forms and the grammar table."""

from pathlib import Path
import struct

VERB, NOUN, PRONOUN, NUMERAL, ADVERB, PREPOSITION, CONJUNCTION, PARTICLE, OTHER = range(1, 10)
VERBAL = {
    "A_LIST", "A_READ", "A_RUN", "A_COPY", "A_RENAME", "A_DELETE", "A_CLEAR",
    "A_USE", "A_CANCEL", "A_LEARN", "A_UNDO", "A_INSTALL", "A_REMOVE",
    "A_DIAG", "A_IMPORT", "A_EXPORT", "A_FORMAT", "A_DESCRIBE",
}
NOMINAL = {
    "A_HELP", "A_STATUS", "A_MEMORY", "A_TIME", "A_TASKS", "A_DEVICES",
    "A_VOLUMES", "A_KNOW", "S_GAME", "S_FILE", "S_DISK", "S_HISTORY",
    "S_APP", "S_SYN", "S_FACT", "S_SKILL", "S_DRIVER", "S_SESSION",
}
PARTS = dict(A_SELF=PRONOUN, S_REF=PRONOUN, S_HERE=ADVERB, S_SOURCE=PREPOSITION,
             S_DEST=PREPOSITION, S_AS=CONJUNCTION, S_AND=CONJUNCTION,
             S_FOR=PREPOSITION, A_YES=PARTICLE, A_NO=PARTICLE)
LEMMA_OVERRIDES = {
    "покажи": "показать", "подскажи": "подсказать", "помоги": "помочь",
    "представься": "представиться", "прочти": "прочитать", "открой": "открыть",
    "выведи": "вывести", "найди": "найти", "дай": "дать", "забудь": "забыть",
    "сыграй": "сыграть", "включи": "включить", "назови": "назвать",
    "запомни": "запомнить", "научись": "научиться", "проверь": "проверить",
    "установил": "установить", "подключил": "подключить", "версию": "версия",
    "её": "она", "его": "он", "их": "они",
}


def indexed(magic, version, entries):
    stream = bytearray(struct.pack("<4sHH", magic, version, len(entries)))
    offset = len(stream) + 2 * (len(entries) + 1)
    for entry in entries:
        stream.extend(struct.pack("<H", offset))
        offset += len(entry)
    stream.extend(struct.pack("<H", offset))
    for entry in entries:
        stream.extend(entry)
    if len(stream) > 8192:
        raise ValueError(f"Dictionary table exceeds one bank: {len(stream)}")
    return bytes(stream)


def part_of_speech(tag, head):
    if head in ("отмена", "диагностика", "импорт", "экспорт", "форматирование"):
        return NOUN
    if head in ("помочь", "помоги", "подскажи", "представься", "вспомни"):
        return VERB
    if head in ("какой", "какие", "какая", "какое"):
        return PRONOUN
    if tag.startswith("S_ORD"):
        return NUMERAL
    if tag in VERBAL:
        return VERB
    if tag in NOMINAL:
        return NOUN
    return PARTS.get(tag, OTHER)


def records(path):
    for line in path.read_text().splitlines():
        if line and not line.startswith("#"):
            yield line.split()


def compile_language(root, header):
    data = root / "data"
    symbols = {"A_NONE": 0}
    words = {}
    lemmas = []
    action_end = 0
    for tag, *tokens in records(data / "lex.txt"):
        if tag in symbols:
            raise ValueError(f"Duplicate symbol {tag}")
        code = symbols[tag] = len(symbols)
        if tag.startswith("A_"):
            action_end = code
        for token in tokens:
            stem, sep, variants = token.partition("+")
            forms = [stem + suffix for suffix in variants.split("/")] if sep else [stem]
            pos = part_of_speech(tag, forms[0])
            infinitive = next((f for f in forms if f.endswith(("ть", "ться", "ти"))), forms[0])
            head = LEMMA_OVERRIDES.get(forms[0], infinitive if pos == VERB else forms[0])
            lemma = head.replace("ё", "е").encode("cp866")
            if not 1 <= len(lemma) <= 24:
                raise ValueError(f"Lemma out of budget: {head}")
            lemma_id = len(lemmas)
            lemmas.append(bytes((code, pos, len(lemma))) + lemma)
            for form in forms:
                binary = form.replace("ё", "е").encode("cp866")
                if not 1 <= len(binary) <= 24:
                    raise ValueError(f"Word out of budget: {form}")
                if binary in words:
                    if lemmas[words[binary]][0] != code:
                        raise ValueError(f"Conflicting lexical forms: {form}")
                else:
                    words[binary] = lemma_id
    header.write_text("enum Symbol {\n" + "".join(f"    {key} = {value},\n" for key, value in symbols.items())
                      + f"    ACTION_END = {action_end},\n    SYMBOL_END = {len(symbols) - 1}\n}};\n")
    forms = []
    for word in sorted(words):
        entry = struct.pack("<HB", words[word], len(word)) + word
        forms.append(entry + bytes(len(entry) % 2))
    lemma_data = indexed(b"DNLM", 1, lemmas)
    cut, bytes_used = 0, 10
    for entry in forms:
        if bytes_used + 2 + len(entry) > 8192:
            break
        bytes_used += 2 + len(entry)
        cut += 1
    extra = indexed(b"DNLX", 3, forms[cut:]) if cut < len(forms) else b""
    lexicon = indexed(b"DNLX", 4 if extra else 3, forms[:cut])
    available = 8192 - ((len(lemma_data) + 1) & ~1)
    if len(extra) > available:
        # DNLX v2 stores unaligned lemma IDs. Keep v4 for the split index.
        extra = indexed(b"DNLX", 2, [entry[:3 + entry[2]] for entry in forms[cut:]])
    if len(extra) > available:
        raise ValueError("Lexical forms and lemmas exceed their two banks")
    rules = bytearray(b"DNRU\x01")
    for clause in records(data / "rules.txt"):
        rules.extend(symbols[name] for name in clause)
    return lexicon, extra, lemma_data, bytes(rules), len(words), len(lemmas)
