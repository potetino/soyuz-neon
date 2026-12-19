"""Compare a decoded NCAT1 listing with a saved CF image, without writing either."""
import argparse
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import dnfs2


def compare(image, listing):
    expected = {'/' + k: None if body is None else len(body)
                for k, body in dnfs2.contents(image)[1].items()}
    rows = json.loads(listing.read_text(encoding='utf-8'))
    actual = {row['path']: None if row['directory'] else row['size'] for row in rows}
    if len(actual) != len(rows):
        raise ValueError('Повторяющиеся пути в каталоге')
    return dict(files=sum(v is not None for v in actual.values()),
                directories=sum(v is None for v in actual.values()),
                missing=sorted(expected.keys() - actual.keys()),
                added=sorted(actual.keys() - expected.keys()),
                changed={k: [expected[k], actual[k]] for k in sorted(expected.keys() & actual.keys())
                         if expected[k] != actual[k]}, match=expected == actual)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('listing', type=Path)
    args = parser.parse_args()
    result = compare(args.image, args.listing)
    print(json.dumps(result, ensure_ascii=False, indent=2))
    sys.exit(0 if result['match'] else 1)
