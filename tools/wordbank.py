"""Compile data-only CP866 extensions. Each hash bucket occupies one checked sector."""
from binascii import crc_hqx
from struct import pack_into
from pathlib import Path
import argparse
import re

ACTIONS = ("help","identity","status","memory","time","tasks","devices","volumes")
LIMITS = {"base":367, "extra":499}  # 33 sectors for the existing lexicon, one for personal data


def compile_words(lines, layer, pages=None):
    items = {}
    for line in lines:
        fields = line.partition("#")[0].split()
        if not fields:
            continue
        code = ACTIONS.index(fields[0])+1
        for token in fields[1:]:
            name = token.lower().replace("ё","е").encode("cp866")
            if not re.fullmatch(rb"[a-z\xA0-\xAF\xE0-\xEF-]{2,24}",name) or name in items:
                raise ValueError(token)
            items[name] = code
    if not items or (pages is not None and not 1 <= pages <= LIMITS[layer]):
        raise ValueError("Empty or oversized dictionary")
    for count in range(pages or 1,(pages or LIMITS[layer])+1):
        groups = [[] for _ in range(count)]
        for word,code in sorted(items.items()):
            groups[crc_hqx(word,65535)%count].append(bytes([len(word),code])+word)
        if all(sum(map(len, group)) <= 500 for group in groups):
            image = bytearray()
            for number, group in enumerate(groups):
                page = bytearray(512)
                pack_into("<4sHHH",page,0,b"NDW1",number,count,len(group))
                data = b"".join(group)
                page[10:10+len(data)] = data
                pack_into("<H",page,510,crc_hqx(page[:510],65535))
                image += page
            return bytes(image)
    raise ValueError("Too many entries or collisions for this layer")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("layer",choices=LIMITS)
    parser.add_argument("source",type=Path)
    parser.add_argument("output",type=Path)
    a=parser.parse_args()
    contents=compile_words(a.source.read_text(encoding="utf-8").splitlines(),a.layer)
    with a.output.open("xb") as out:
        out.write(contents)


def reference(source, header=None):
    """Read-only NEON.REF. One CRC-checked page per article, sorted RAM index."""
    import textwrap
    keys, pages = {}, bytearray()
    for row in source.read_text(encoding="utf8").splitlines():
        if not row or row.startswith("#"):
            continue
        names, answer = row.split("\t")
        number = len(pages)//512
        for name in names.split("|"):
            key = name.lower().replace("ё","е").encode("cp866")
            tag = (crc_hqx(key,65535)+2*key[0])&65535
            if tag in keys or not re.fullmatch(rb"[a-z0-9\xa0-\xaf\xe0-\xef_ -]{1,96}",key) or b" ".join(key.split())!=key:
                raise ValueError(name)
            keys[tag] = number
        # The display font reserves byte values 250 and 251 for quotes.
        answer=answer.translate(str.maketrans("«»–",bytes([250,251,45]).decode("cp866")))
        body=names.lower().replace("ё","е").encode('cp866')+b'\0'+"\n".join(textwrap.wrap(answer,59)).encode("cp866")
        if len(body)>507 or not body or number>=255:
            raise ValueError(names)
        page=bytearray(512)
        page[0]=number
        page[1:1+len(body)]=body
        pack_into("<H",page,510,crc_hqx(page[:510],65535))
        pages+=page
    if header:
        # Store aliases in the data page. Validate the exact key on a hash hit.
        with header.open('w') as f:
            f.write('static const struct {u16 hash; u8 page;} topics[] = {\n')
            for h in sorted(keys):
                f.write('    {%d,%d},\n'%(h,keys[h]))
            f.write('};\nstatic const u16 checks[]={'+','.join(str(int.from_bytes(pages[j:j+2],'little')) for j in range(510,len(pages),512))+'};\n')
    return bytes(pages)


def morphology(source, header=None):
    """Bucket by CRC, never split equal hashes. Retain full key for comparison."""
    from collections import defaultdict
    groups=defaultdict(bytearray)
    seen=set()
    for line in source.read_text().splitlines():
        if not line or line.startswith('#'):continue
        form,lemma,features=line.split('\t')
        if form in seen or any(not re.fullmatch('[а-я]{2,24}',s) for s in (form,lemma)):
            raise ValueError(line)
        seen.add(form)
        a,b=form.encode('cp866'),lemma.encode('cp866')
        n=0
        while n<min(len(a),len(b)) and a[n]==b[n]:n+=1
        groups[crc_hqx(a,65535)]+=bytes([len(a),n,len(b)-n,int(features)])+a+b[n:]
    pages=[]
    for key,records in sorted(groups.items()):
        if len(records)>507:raise ValueError('Overflow')
        if not pages or len(pages[-1][1])+len(records)>509:
            pages.append([key,bytearray(len(pages).to_bytes(2,'little'))])
        pages[-1][1]+=records
    result=bytearray()
    index=[]
    for key,raw in pages:
        buf=raw.ljust(510,b'\0')
        crc=crc_hqx(buf,65535)
        result+=buf+crc.to_bytes(2,'little')
        index.append('{%d,%d}'%(key,crc))
    if header:
        header.write_text('static const struct { u16 low, crc; } morph_index[]={'+','.join(index)+'};\n#define MORPH_COUNT %d\n'%len(seen))
    return bytes(result)
