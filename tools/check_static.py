"""Refuses a payload whose static memory (its zero-filled data) is too large for the console.

Seen twice on a CFI-1216A with firmware 12.20, 2026-12-06: a build with 23.0 MB and one with 23.7 MB of static
memory took the whole console down seconds after it started; builds with 19.5 to 19.7 MB run. Large buffers
belong on the heap (malloc when needed), not in static arrays.

    python tools/check_static.py ps5-export-bridge.elf [limit in MB]
"""

import struct
import sys

LIMIT_MB = 21.0


def static_mb(path: str) -> float:
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 2:
        raise SystemExit(f"{path}: not a 64-bit ELF")
    (phoff,) = struct.unpack_from("<Q", data, 32)
    phentsize, phnum = struct.unpack_from("<HH", data, 54)
    total = 0
    for i in range(phnum):
        kind, _, _, _, _, filesz, memsz, _ = struct.unpack_from("<IIQQQQQQ", data, phoff + i * phentsize)
        if kind == 1:  # PT_LOAD: what is not in the file is zero-filled at load
            total += memsz - filesz
    return total / 1e6


if __name__ == "__main__":
    limit = float(sys.argv[2]) if len(sys.argv) > 2 else LIMIT_MB
    mb = static_mb(sys.argv[1])
    if mb > limit:
        print(f"{sys.argv[1]}: {mb:.2f} MB of static memory, more than {limit} MB. Builds above about 23 MB took the "
              f"console down (2026-12-06). Move the largest static buffers to the heap (malloc when needed).")
        sys.exit(1)
    print(f"{sys.argv[1]}: {mb:.2f} MB of static memory (limit {limit} MB)")
