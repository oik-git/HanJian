"""Rebuild or verify HanJian.dat with Python's standard library (Python 3.8+)."""
import argparse
import hashlib
import io
from itertools import accumulate, groupby
import os
from pathlib import Path
import struct
import tempfile
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "third_party/opencc/dictionary"
WHEEL_SHA256 = "41b3b92943c7bed291f448e9c7fad4b577c8c2eae30fcfe5a74edf8818493aa6"
OUTPUT_SHA256 = "4f9c6c761b69b2924b88f6944c6e6775970b50197b43d7a9ccd6dfc30efe7da6"
# Order defines dictionary precedence within each conversion stage.
SOURCES = (
    ("TWPhrasesRev", "85059c3722d6098a44db23d78ef583fb10e34002c5ea717ab738d3b170d48d14"),
    ("TWVariantsRevPhrases", "bef60ceb4e57b6b062351406cb5d4644875574231d64787e03711317b7e773f3"),
    ("TWVariantsRev", "1ea2b90f85eea6a2c9440716beee3268c740408caa334aa890bb4a35833f1b72"),
    ("TSPhrases", "b2ef895dd4953b4bb77fc8ef8d26a2a9ca6d43a760ed9a1d767672cfafa6324f"),
    ("TSCharacters", "6b5a0a799bea2bb22c001f635eaa3fc2904310f0c08addbff275477a80ecf09a"),
)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def utf16_units(text):
    raw = text.encode("utf-16-le")
    return struct.unpack(f"<{len(raw) // 2}H", raw)


def verify_wheel(path):
    raw = path.read_bytes()
    if sha256(raw) != WHEEL_SHA256:
        raise ValueError("The supplied wheel differs from the pinned PyPI release")
    with ZipFile(io.BytesIO(raw)) as z:
        for name, _ in SOURCES:
            file = name + ".txt"
            if z.read("opencc/dictionary/" + file) != (SOURCE / file).read_bytes():
                raise ValueError(f"Vendor copy differs from the wheel: {file}")
        for name, member in (
            ("Apache-2.0.txt", "opencc_python_reimplemented-0.1.7.dist-info/LICENSE.txt"),
            ("OpenCC-NOTICE.txt", "opencc/NOTICE.txt"),
        ):
            if z.read(member) != (ROOT / "licenses" / name).read_bytes():
                raise ValueError(f"License or attribution file differs from the wheel: {name}")


def build():
    strings, records, groups = [], [], []
    offsets = {}

    def intern(units):
        if units not in offsets:
            offsets[units] = len(strings)
            strings.extend(units)
        return offsets[units]

    for table, (name, expected_hash) in enumerate(SOURCES):
        data = (SOURCE / (name + ".txt")).read_bytes()
        if sha256(data) != expected_hash:
            raise ValueError(f"{name}.txt differs from the pinned dictionary")
        entries = {}
        for row in data.decode("utf-8").splitlines():
            word, translations = row.split("\t")
            entries[word] = translations.split(" ")[0]
        # OpenCC prioritizes longer keys by Unicode code points. On disk the
        # native engines compare 16-bit units, hence the secondary width group.
        rows = []
        for word, translation in entries.items():
            key = utf16_units(word)
            rows.append(((-len(word), len(key)), key, utf16_units(translation)))
        for (_, width), subset in groupby(sorted(rows), key=lambda row: row[0]):
            start = len(records)
            pages = [0] * 256
            for _, key, value in subset:
                pages[key[0] >> 8] += 1
                records.append((intern(key), intern(value), len(value), width))
            # One absolute start offset for each high byte, plus a sentinel.
            bounds = tuple(accumulate(pages, initial=start))
            groups.append((table, width, start, len(records) - start, *bounds))
    out = io.BytesIO()
    out.write(struct.pack("<8s4I", b"HJDICT01", len(groups), len(records), len(strings), 0))
    for group in groups:
        out.write(struct.pack("<261H", *group))
    for record in records:
        out.write(struct.pack("<HHBB", *record))
    out.write(struct.pack(f"<{len(strings)}H", *strings))
    data = out.getvalue()
    if sha256(data) != OUTPUT_SHA256:
        raise ValueError("Generated HJDICT01 dictionary differs from the release")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ROOT / "data/HanJian.dat")
    parser.add_argument("--check", action="store_true", help="compare without writing")
    parser.add_argument("--verify-wheel", type=Path, help="verify vendored inputs against a local wheel")
    args = parser.parse_args()
    if args.verify_wheel:
        verify_wheel(args.verify_wheel)
    data = build()
    if args.check:
        if args.output.read_bytes() != data:
            raise SystemExit(f"Dictionary does not match: {args.output}")
    else:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        temp = None
        try:
            with tempfile.NamedTemporaryFile(dir=args.output.parent, delete=False) as tmp:
                temp = Path(tmp.name)
                tmp.write(data)
            temp.chmod(0o644)
            os.replace(temp, args.output)
        finally:
            if temp is not None:
                temp.unlink(missing_ok=True)
    print(f"{sha256(data)}  {args.output} ({len(data)} bytes)")


if __name__ == "__main__":
    main()
