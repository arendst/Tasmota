#!/usr/bin/env python3
"""Check `json_unescape()` of the JSMN parser against Python's json module.

Builds lib/default/jsmn-shadinger-1.0/src/jsmn.cpp natively, feeds it JSON
string bodies (as produced by `json.dumps(..., ensure_ascii=True)`, i.e. with
`\\uXXXX` escapes for every non-ASCII character) and compares the in-place
unescaped bytes with the UTF-8 encoding of the original string.

Run: python3 tests/test_json_unescape.py
"""
from __future__ import annotations
import json
import random
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
JSMN = ROOT / "lib/default/jsmn-shadinger-1.0/src"

HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include "jsmn.h"
int main(void) {
  static char line[8192];
  while (fgets(line, sizeof(line), stdin)) {
    size_t n = strlen(line);
    if (n && line[n-1] == '\n') { line[--n] = 0; }
    json_unescape(line);
    for (const unsigned char *p = (const unsigned char*)line; *p; p++) { printf("%02x", *p); }
    printf("\n");
  }
  return 0;
}
'''

FIXED = [
    "",
    "plain ascii",
    "Küche",                      # 2-byte UTF-8
    "été",
    "€ 10",                       # 3-byte UTF-8
    "中文",
    "\U0001F600",                      # surrogate pair -> 4-byte UTF-8
    "a\U0001F44Db\U00010348c",
    "\x01\x1f\x7f",                    # control characters
    "quote \" backslash \\ slash /",
    "tab\tnewline\nreturn\r",
]


def random_string(rnd: random.Random) -> str:
    out = []
    for _ in range(rnd.randint(0, 12)):
        k = rnd.random()
        if k < 0.3:
            out.append(chr(rnd.randint(0x20, 0x7e)))
        elif k < 0.5:
            out.append(chr(rnd.randint(0x80, 0x7ff)))
        elif k < 0.75:
            c = rnd.randint(0x800, 0xfffd)
            if 0xd800 <= c <= 0xdfff:
                c = 0xe000
            out.append(chr(c))
        elif k < 0.9:
            out.append(chr(rnd.randint(0x10000, 0x10ffff)))
        else:
            out.append(chr(rnd.randint(0x01, 0x1f)))
    return "".join(out)


def main() -> int:
    cxx = shutil.which("g++") or shutil.which("clang++")
    if cxx is None:
        print("SKIP: no C++ compiler found")
        return 0
    rnd = random.Random(1)
    cases = FIXED + [random_string(rnd) for _ in range(5000)]
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / "harness.cpp").write_text(HARNESS)
        exe = tmp / "unescape"
        subprocess.run([cxx, "-O1", "-g", "-fsanitize=address,undefined", "-I", str(JSMN),
                        str(tmp / "harness.cpp"), str(JSMN / "jsmn.cpp"), "-o", str(exe)],
                       check=True)
        lines = [json.dumps(s, ensure_ascii=True)[1:-1] for s in cases]
        res = subprocess.run([str(exe)], input="\n".join(lines) + "\n",
                             capture_output=True, text=True, check=True)
    got = res.stdout.split("\n")
    failures = 0
    for s, escaped, hexout in zip(cases, lines, got):
        expected = s.encode("utf-8").hex()
        if hexout != expected:
            failures += 1
            if failures <= 10:
                print(f"FAIL {escaped!r}: got {hexout} expected {expected}")
    print(f"{len(cases) - failures}/{len(cases)} strings unescaped correctly")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
