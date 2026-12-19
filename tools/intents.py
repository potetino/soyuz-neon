"""Compile command variants into first-letter ranges for the PDP-11 banks."""
from collections import defaultdict
from contextlib import ExitStack
import json


def generate(source, output, *, separate=None):
    groups = defaultdict(dict)
    for index, line in enumerate(source.read_text().splitlines(), 1):
        if not line or line.startswith("#"):
            continue
        group, command, *variants = line.split("|")
        for variant in variants:
            arg = variant.endswith(" *")
            key = variant.removesuffix(" *").lower().replace("ё", "е")
            if not key or not command or len(command) > 96 or not group.isidentifier():
                raise ValueError(f"{source}:{index}: invalid alias")
            if (key, arg) in groups[group]:
                raise ValueError(f"{source}:{index}: repeated alias {key}")
            groups[group][key, arg] = command
    quote = lambda value: json.dumps(value, ensure_ascii=False)
    with ExitStack() as files:
        default = files.enter_context(output.open("w"))
        streams = {key: files.enter_context(path.open("w"))
                   for key, path in (separate or {}).items()}
        for group, rules in groups.items():
            stream = streams.get(group, default)
            stream.write(f"static const Alias {group}_aliases[] = {{\n")
            ordered = sorted(rules, key=lambda key: (key[0].encode("cp866")[0], -len(key[0])))
            for key, arg in ordered:
                command = rules[key, arg]
                verb = quote(command)
                if arg:
                    verb = '"\\001' + verb[1:]
                stream.write(f"    {{{quote(key)}, {verb}}},\n")
            stream.write("};\n")
    return sum(map(len, groups.values()))


def help_pages(source, output):
    """Enforce the 60-column viewport before linking any help page."""
    with output.open("w") as stream:
        for page in source.read_text().strip().split("@")[1:]:
            header, *lines = page.rstrip().splitlines()
            name, title = header.split("|")
            if not name.isidentifier() or len(title) > 42 or len(lines) > 20:
                raise ValueError(header)
            stream.write(f'static const char {name}[] = "{title}\\0"\n')
            for line in lines:
                label, example = line.split("|")
                if len(label) > 22 or len(example) > 37:
                    raise ValueError(f"Help row too wide: {line}")
                stream.write(f'    "{label}\\0{example}\\0"\n'.replace(
                    "\\0", "\\000"))
            stream.write('    "";\n')
