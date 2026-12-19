"""Assemble bounded DN application records from UTF-8 JSON."""
import json

def compile_apps(path):
    files = []
    for entry in json.loads(path.read_text()):
        out = bytearray(b"DNAP\x01")
        if len(entry["steps"]) > 15:
            raise ValueError(f"Too many steps: {entry['file']}")
        for step in entry["steps"]:
            if step[0] == "say":
                out.append(1)
                lines = step[1:]
            elif step[0] == "ask":
                out.extend((2, ord(str(step[2]))))
                lines = [step[1], step[3], step[4]]
            else:
                raise ValueError(f"Unknown application operation {step[0]!r}")
            for line in lines:
                data = line.encode("cp866")
                if not 1 <= len(data) <= 255 or any(c < 32 and c != 10 for c in data):
                    raise ValueError("Invalid DN application string")
                out.append(len(data))
                out.extend(data)
        out.append(0)
        if len(out) > 512:
            raise ValueError(f"Program does not fit in one block: {entry['file']}")
        files.append((entry["file"], 2 if entry["type"] == "game" else 4, 0, bytes(out)))
    return files
