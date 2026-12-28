#!/usr/bin/env python3
"""Run the demo programs under the hosted `por` binary and compare
with the expected output files (tests/hosted/*.expected).  This is
the ground truth the freestanding kernel must reproduce byte-for-byte
on the serial console (see tools/qemu_test.sh).

Also runs the vendored-language examples that should be portable to
the kernel (showcase, fizzbuzz, wordcount, stats) and checks their
golden outputs.  Network/filesystem-hosted examples are excluded.
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
POR = os.environ.get("POORIA_POR") or os.path.join(ROOT, "tools/build/por")


def run_por(args, stdin_data=None, cwd=None):
    return subprocess.run([POR] + args, input=stdin_data,
                          capture_output=True, text=True, cwd=cwd, timeout=60)


def main():
    failures = 0

    def check(name, got, want):
        nonlocal failures
        if got == want:
            print(f"PASS {name}")
        else:
            failures += 1
            print(f"FAIL {name}")
            print("--- expected ---")
            print(want, end="" if want.endswith("\n") else "\n")
            print("--- got ---")
            print(got, end="" if got.endswith("\n") else "\n")

    if not os.path.exists(POR):
        print(f"hosted por binary not found at {POR}", file=sys.stderr)
        print("run: tools/host_por.sh tools/build/por", file=sys.stderr)
        return 2

    # demo programs with golden outputs
    hosted_dir = os.path.join(ROOT, "tests", "hosted")
    for prog, stdin_data in [("hello", None), ("fizzbuzz", None),
                             ("features", None), ("echo", "Ada Lovelace\n")]:
        expected_path = os.path.join(hosted_dir, f"{prog}.expected")
        if not os.path.exists(expected_path):
            print(f"SKIP {prog} (no golden file)")
            continue
        with open(expected_path) as f:
            want = f.read()
        with tempfile.TemporaryDirectory() as td:
            r = run_por(["run", os.path.join(ROOT, "programs", f"{prog}.pooria")],
                        stdin_data=stdin_data, cwd=td)
            check(f"hosted {prog} (exit={r.returncode})", r.stdout, want)

    # error program: must fail with division by zero on stderr
    r = run_por(["run", os.path.join(ROOT, "programs", "error.pooria")])
    if r.returncode == 1 and "division by zero" in r.stderr:
        print("PASS hosted error")
    else:
        failures += 1
        print(f"FAIL hosted error (exit={r.returncode}, stderr={r.stderr!r})")

    # pooria-language examples that are freestanding-viable
    lang = ROOT  # examples live in the language repo; fetch if present
    examples = {
        "showcase": None,
        "fizzbuzz": None,
        "wordcount": None,
        "stats": None,
    }
    lang_dir = os.path.join(ROOT, "tools/build/pooria-language")
    if not os.path.isdir(lang_dir):
        print("SKIP language examples (tools/build/pooria-language not cloned)")
    else:
        for name in examples:
            src = os.path.join(lang_dir, "examples", f"{name}.pooria")
            golden = os.path.join(lang_dir, "tests", f"{name}.expected")
            if not (os.path.exists(src) and os.path.exists(golden)):
                # fall back to checking it simply runs cleanly
                if os.path.exists(src):
                    r = run_por(["run", src])
                    if r.returncode == 0:
                        print(f"PASS language example {name} (ran clean)")
                    else:
                        failures += 1
                        print(f"FAIL language example {name}: {r.stderr}")
                continue
            with open(golden) as f:
                want = f.read()
            r = run_por(["run", src])
            check(f"language example {name}", r.stdout, want)

    print("RESULT:", "PASS" if failures == 0 else f"FAIL ({failures} failures)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
