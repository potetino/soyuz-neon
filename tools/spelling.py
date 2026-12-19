"""Build length buckets for safe corrections and a table of built-in app names."""
import json
from pathlib import Path

# Registry commands, scripts and executable names are deliberately not spell targets.
APPS = ('файловый менеджер', 'блокнот', 'менеджер приложений', 'змейка',
        'аргон', 'a2pico', 'калькулятор','настройки','монитор','плеер',
        'просмотр изображений', 'архиватор', 'дисковая утилита')

def generate(data: Path, work: Path):
    roles = ['UNKNOWN', 'AMBIGUOUS']
    forms = {}
    def add(role, word, exact):
        if role not in roles:
            roles.append(role)
        if word in forms and forms[word][0] != role:
            raise ValueError((word, role, forms[word]))
        forms[word] = (role, exact or not word.isalpha() or len(word) < 5)
    for line in (data/'corrections.txt').read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        role, *words = line.split()
        for word in words:
            add(role, word.lstrip('!'), word.startswith('!'))
    patterns = []
    for line in (data/'intents.txt').read_text().splitlines():
        if not line.startswith('app|'):
            continue
        _, name, *aliases = line.split('|')
        if name not in APPS:
            continue
        for option in aliases:
            tokens = option.split()
            if len(tokens) > 2:
                continue
            codes = []
            for word in tokens:
                if word not in forms:
                    role = 'APP'+str(APPS.index(name)) if len(tokens)==1 else 'NAME'+str(len(roles))
                    add(role, word, False)
                codes.append(forms[word][0])
            if (codes, APPS.index(name)) not in patterns:
                patterns.append((codes, APPS.index(name)))
    if len(roles) >= 128:
        raise ValueError("role budget")
    (work/'roles.h').write_text('enum WordRole { '+', '.join('W_'+s for s in roles)+' };\n')
    quote=lambda s: json.dumps(s, ensure_ascii=False)
    with (work/'app_names.h').open('w') as f:
        f.write('static const char *const names[] = {'+', '.join(map(quote, APPS))+'};\n')
        f.write('static const struct { u8 first, second, app; } patterns[] = {\n')
        for codes, idx in patterns:
            a,b=(codes+['UNKNOWN'])[:2]
            f.write(f'    {{W_{a},W_{b},{idx}}},\n')
        f.write('};\n')
    buckets=[]
    with (work/'candidates.h').open('w') as f:
        f.write('static const u8 candidates[] = {\n')
        pos=0
        for length in range(25):
            buckets.append(pos)
            for word,(role,exact) in sorted(forms.items()):
                if not 1 <= len(word) <= 24 or word != word.lower():
                    raise ValueError(word)
                if len(word)!=length:
                    continue
                octets=word.encode('cp866')
                f.write('    W_'+role+(' | 128' if exact else '')+', '+', '.join(map(str,octets))+',\n')
                pos+=length+1
        f.write('};\nstatic const u16 offsets[] = {'+', '.join(map(str,buckets+[pos]))+'};\n')
    return len(forms)


def meanings(data: Path, work: Path):
    """Compile collision-checked CP866 keyword lists for the window and dialog routes."""
    from binascii import crc_hqx
    groups = [[] for _ in range(128)]
    roles = ['UNKNOWN']
    seen = set()
    for line in (data/'meaning.txt').read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        name, *forms = line.split()
        if name in roles or not name.isidentifier() or len(roles) >= 255:
            raise ValueError(name)
        for form in forms:
            key = form.encode('cp866')
            if key in seen or not 0 < len(key) < 25 or form != form.lower():
                raise ValueError(form)
            seen.add(key)
            groups[crc_hqx(key, 65535) & 127].append(bytes((len(key), len(roles))) + key)
        roles.append(name)
    (work/'meaning_ids.h').write_text('enum MeaningId { ' + ', '.join('R_'+n for n in roles) + ' };\n')
    # The fallback may repair one word, never filenames or arbitrary app IDs.
    repairable={'MEM','TASK','DEVICE','TIME','EDITOR','FILES','CALC','FS','TEXT'}
    with (work/'repair.h').open('w') as f:
        f.write('static const struct { u8 role, length; const char *word; } repairs[] = {\n')
        for row in (data/'meaning.txt').read_text().splitlines():
            if not row or row.startswith('#'): continue
            name,*words=row.split()
            if name not in repairable: continue
            for key in words:
                if len(key)>=6 and key.isalpha():
                    f.write('    {R_%s,%d,"%s"},\n'%(name,len(key),key))
        f.write('};\n')
    body = bytearray()
    index = []
    for group in groups:
        index.append(len(body))
        body.extend(b''.join(group) + b'\0')
    with (work/'meaning_table.h').open('w') as out:
        out.write('static const u16 start_at[] = {' + ','.join(map(str,index)) + '};\n')
        out.write('static const u8 tokens[] = {\n')
        for i in range(0,len(body),16):
            out.write(','.join(map(str,body[i:i+16])) + ',\n')
        out.write('};\n')
    return len(seen)
