"""Check the native conversion library, its Unicode handling and dictionary validation."""

import argparse
import ctypes as C
import hashlib
import json
from pathlib import Path
import struct
import tempfile
import time


def utf16(value):
    encoded = value.encode("utf-16-le", "surrogatepass") + bytes(2)
    return (C.c_uint16 * (len(encoded) // 2)).from_buffer_copy(encoded)


def load_test_library(path):
    lib = C.CDLL(str(path.resolve()))
    pointer = C.POINTER(C.c_uint16)
    lib.engine_test_run.argtypes = [pointer, C.c_int, C.c_char_p]
    lib.engine_test_run.restype = pointer
    lib.engine_test_length.argtypes = [pointer]
    lib.engine_test_length.restype = C.c_size_t
    lib.engine_test_release.argtypes = [pointer]
    lib.engine_test_release.restype = None

    def run(text, mode, dictionary):
        source = utf16(text) if text is not None else None
        name = str(dictionary).encode("utf-8") if dictionary is not None else None
        result = lib.engine_test_run(source, mode, name)
        if not result:
            return None
        try:
            units = lib.engine_test_length(result)
            return C.string_at(result, units * 2).decode("utf-16-le", "surrogatepass")
        finally:
            lib.engine_test_release(result)

    return run


def compare(actual, expected, label):
    if actual != expected:
        raise AssertionError(f"{label}: conversion mismatch")


def reject_bad_files(convert, dictionary, scratch):
    raw = dictionary.read_bytes()
    groups = struct.unpack_from("<I", raw, 8)[0]
    records_offset = 24 + groups * 522
    path = scratch / "临时词典 📚.dat"
    path.write_bytes(raw)
    compare(convert("軟體", 1, path), "软件", "UTF-8 dictionary path")
    # Renaming and reopening for writing checks that the Windows view was released.
    moved = path.with_name("再開.dat")
    path.rename(moved)
    moved.unlink()
    compare(convert(None, 1, dictionary), None, "null text")
    compare(convert("一", 1, None), None, "null file")
    compare(convert("一", 1, path), None, "missing file")
    failures = [b"", raw[:23], raw[:-1], raw + b"x", bytes(1024 * 1024 + 1)]
    for location, width, value in [
        (0, 1, 0), (8, 4, 0xffffffff), (16, 4, 0), (20, 4, 1),
        (24, 2, 5), (26, 2, 0), (28, 2, 1), (30, 2, 0xffff),
        (32 + 2, 2, 0xffff), (records_offset, 2, 0xffff),
        (records_offset + 2, 2, 0xffff), (records_offset + 4, 1, 0),
        (records_offset + 5, 1, 0),
    ]:
        mutated = bytearray(raw)
        mutated[location:location + width] = value.to_bytes(width, "little")
        failures.append(mutated)
    for index, contents in enumerate(failures):
        path.write_bytes(contents)
        compare(convert("繁體", 1, path), None, f"invalid dictionary {index}")
    return len(failures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("dictionary", type=Path)
    args = parser.parse_args()
    dictionary = args.dictionary.resolve()
    run = load_test_library(args.library)
    result = {"dictionary_sha256": hashlib.sha256(dictionary.read_bytes()).hexdigest()}
    examples = [("", "", ""), ("軟體 滑鼠", "软体 滑鼠", "软件 鼠标"),
                ("頭髮\n乾燥！", "头发\n干燥！", "头发\n干燥！"),
                ("ABC\t👨🏿‍💻𠮷é\ufe0f", "ABC\t👨🏿‍💻𠮷é\ufe0f", "ABC\t👨🏿‍💻𠮷é\ufe0f")]
    for mode in (0, 1):
        for source, base, regional in examples:
            compare(run(source, mode, dictionary), (base, regional)[mode], "handwritten sample")
        # Cocoa NSString can expose isolated UTF-16 surrogate units.
        compare(run("\udfff繁體\ud800", mode, dictionary), "\udfff繁体\ud800", "isolated surrogates")
    with tempfile.TemporaryDirectory() as scratch:
        result["malformed_files_rejected"] = reject_bad_files(run, dictionary, Path(scratch))
    result["million_utf16_units_ms"] = []
    source = "繁體中文" * 250000
    for mode in (0, 1):
        start = time.perf_counter()
        actual = run(source, mode, dictionary)
        elapsed = (time.perf_counter() - start) * 1000
        compare(actual, "繁体中文" * 250000, "million UTF-16 units")
        result["million_utf16_units_ms"].append(round(elapsed, 1))
    result["modes"] = 2
    print(json.dumps(result, ensure_ascii=True))


if __name__ == "__main__":
    main()
