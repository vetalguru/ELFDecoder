#!/usr/bin/env python3
"""Packs test data with zlib and Zstandard for tests/unpack_test.cpp, which makes the same data to compare.

Usage: tools/make_packed_files.py

Needs libzstd.so.1. Another version of the libraries can pack in another way, that is no problem for the tests.
"""

import ctypes
import zlib
from pathlib import Path

LEVEL, CHECKSUM, MINIMUM_MATCH, STRATEGY, TARGET_BLOCK = 100, 201, 105, 107, 130


def number_list(count: int, seed: int) -> list[int]:
    """The linear congruential generator that the test has too."""
    numbers = []
    for _ in range(count):
        seed = (seed * 1103515245 + 12345) % 2**31
        numbers.append(seed >> 16)
    return numbers


def make_text(size: int, seed: int) -> bytes:
    """Words from few letters, some of them more frequent."""
    return bytes(b"etaoinshr ldcumfpgwybvk\n"[min(value % 24, value // 24 % 24)] for value in number_list(size, seed))


def make_noise(size: int, seed: int) -> bytes:
    return bytes(value % 256 for value in number_list(size, seed))


def make_repeated(size: int, seed: int) -> bytes:
    """The same short pieces again and again."""
    piece = make_text(400, seed)
    data = b""
    for value in number_list(size, seed + 1):
        if len(data) >= size:
            break
        start = value % 300
        data += piece[start : start + value // 300 % 90 + 4]
    return data[:size]


def zstd(data: bytes, **parameters: int) -> bytes:
    library = ctypes.CDLL("libzstd.so.1")
    library.ZSTD_createCCtx.restype = ctypes.c_void_p
    library.ZSTD_compress2.restype = ctypes.c_size_t
    context = ctypes.c_void_p(library.ZSTD_createCCtx())
    names = {"level": LEVEL, "checksum": CHECKSUM, "target": TARGET_BLOCK}
    for name, value in parameters.items():
        library.ZSTD_CCtx_setParameter(context, names[name], value)
    buffer = ctypes.create_string_buffer(len(data) + 1000)
    size = library.ZSTD_compress2(context, buffer, ctypes.c_size_t(len(buffer)), data, ctypes.c_size_t(len(data)))
    library.ZSTD_freeCCtx(context)
    return buffer.raw[:size]


def deflate(data: bytes, level: int, strategy: int = zlib.Z_DEFAULT_STRATEGY) -> bytes:
    packer = zlib.compressobj(level, strategy=strategy)
    return packer.compress(data) + packer.flush()


def main() -> None:
    files = {
        "empty.zlib": deflate(b"", 6),
        "stored.zlib": deflate(make_noise(3000, 1), 0),
        "fixed.zlib": deflate(make_text(3000, 2), 9, zlib.Z_FIXED),
        "text.zlib": deflate(make_text(20000, 3), 9),
        "repeated.zlib": deflate(make_repeated(50000, 4), 9),
        "zeros.zlib": deflate(bytes(100000), 9),
        "empty.zst": zstd(b"", level=3, checksum=1),
        "short.zst": zstd(make_text(10, 5), level=3, checksum=1),
        "noise.zst": zstd(make_noise(3000, 6), level=3, checksum=1),
        "text.zst": zstd(make_text(20000, 7), level=19, checksum=1),
        "small-text.zst": zstd(make_text(300, 8), level=19),
        "repeated.zst": zstd(make_repeated(300000, 9), level=19, checksum=1),
        "fast.zst": zstd(make_repeated(300000, 10), level=1, target=1500),
        "zeros.zst": zstd(bytes(200000), level=3, checksum=1),
    }
    directory = Path(__file__).parent.parent / "tests/data/packed"
    for name, data in files.items():
        (directory / name).write_bytes(data)
        print(f"{name}: {len(data)} bytes")


if __name__ == "__main__":
    main()
