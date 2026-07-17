#!/usr/bin/env python3
"""Compile a .lua script to .rbc for the test suite (make's build/%.rbc
rule). Plain python3 + stdlib only, same as tests/tools/."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "suota"))
from sr08_suota import lang  # noqa: E402


def main() -> int:
    src, out = sys.argv[1], sys.argv[2]
    try:
        with open(src, "r", encoding="utf-8") as f:
            blob = lang.compile(f.read())
    except lang.LangError as e:
        print(f"{src}: {e}", file=sys.stderr)
        return 1
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    with open(out, "wb") as f:
        f.write(blob)
    return 0


if __name__ == "__main__":
    sys.exit(main())
