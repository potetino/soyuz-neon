"""Optional offline regeneration. Source data: OpenCorpora, CC BY-SA 3.0.
pymorphy3 2.0.6 and pymorphy3-dicts-ru 2.4.417150.4580142. Normal builds
use the checked-in CP866-compatible TSV and need neither dependency."""
from pathlib import Path
from collections import Counter,defaultdict
import re,pymorphy3
def main():
    morph=pymorphy3.MorphAnalyzer()
    corpus=Counter()
    for path in ['data/meaning.txt','data/neon-reference.txt','data/help.txt','data/intents.txt','data/app_intents.txt','sdk/README.md','tools/lesson.py','docs/neodia-0.6-plan.md','NEODIA_STATUS_2026-12-14.md']:
        corpus.update(re.findall('[а-яё]{3,24}',Path(path).read_text().lower()))
    ordered='устройство оборудование диск накопитель процессор каталог приложение документ редактор задача программа память настройка системный свободный доступный оперативный файловый параметр проводник процесс окно команда активный плата файл текстовый калькулятор директория компьютер вычислитель компилятор словарь сеть навык справочник дисплей подсказывать объяснить открыть показать закрыть находить запустить'.split()
    useful=defaultdict(dict)
    seen=set()
    cases='nomn gent datv accs ablt loct'.split()
    for token in ordered+[w for w,c in corpus.most_common()]:
        p=morph.parse(token)[0]
        if not p.is_known or p.normal_form in seen or p.tag.POS not in ('NOUN','ADJF','INFN','VERB'):continue
        if set(p.tag.grammemes)&{'Name','Surn','Patr','Abbr','Geox','Orgn','Sgtm','Init','Trad'}:continue
        normal=p.normal_form.replace('ё','е')
        if not 3<=len(normal)<=22 or not re.fullmatch('[а-я]+',normal):continue
        seen.add(p.normal_form)
        for x in p.lexeme:
            word=x.word.replace('ё','е')
            if not 3<=len(word)<=24 or not re.fullmatch('[а-я]+',word):continue
            tag=x.tag
            if tag.POS not in ('NOUN','ADJF','INFN','VERB'):continue
            code={'NOUN':1,'ADJF':2,'INFN':3,'VERB':4}[tag.POS]
            if tag.number=='plur':code+=8
            if tag.case in cases:code+=16*(1+cases.index(tag.case))
            useful[word].setdefault(normal,set()).add(code)
        if len(useful)>=5800:break
    with open('data/morph.tsv','w') as out:
        print('# OpenCorpora https://opencorpora.org/ — CC BY-SA 3.0 https://creativecommons.org/licenses/by-sa/3.0/ ; selection and normalization by tools/make_forms.py',file=out)
        for w,forms in sorted(useful.items()):
            if len(forms)!=1:continue
            lemma,codes=next(iter(forms.items()))
            # Do not guess case or number where the spelling is ambiguous.
            code=min(codes) if len(codes)==1 else min(codes)%8+128
            print(w,lemma,code,sep='\t',file=out)
    print(len(seen),len(useful))
if __name__=='__main__':main()
