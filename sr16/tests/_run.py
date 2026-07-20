"""Minimal test runner so tests need no pytest (the host Python is PEP-668
externally-managed). Test files stay pytest-compatible: they are plain
`test_*` functions; this just runs them when a file is executed directly."""
import sys, traceback


def run(g):
    fails = 0
    for name in sorted(g):
        fn = g[name]
        if name.startswith("test_") and callable(fn):
            try:
                fn()
                print("ok   ", name)
            except Exception:
                fails += 1
                print("FAIL ", name)
                traceback.print_exc()
    if fails:
        print("%d FAILED" % fails)
        sys.exit(1)
    print("all passed")
