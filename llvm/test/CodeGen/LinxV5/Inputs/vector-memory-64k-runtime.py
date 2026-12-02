#!/usr/bin/env python3
"""Run the compiled 32/64 KiB copies on gfrun.

Usage: python3 vector-memory-64k-runtime.py LLVM_BIN GFRUN
"""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("llvm_bin", type=Path)
    parser.add_argument("gfrun", type=Path)
    args = parser.parse_args()
    tools = args.llvm_bin.resolve()
    triple = "linx64v5-unknown-linux-musl"

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)

        def run(command):
            result = subprocess.run(command, cwd=work, text=True,
                                    stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, timeout=60)
            if result.returncode:
                raise RuntimeError(result.stdout)
            return result.stdout

        (work / "copy.ld").write_text("""
PHDRS { text PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); }
SECTIONS {
  . = 0x10000;
  .text : { *(.text*) } :text
  . = 0x20000;
  .data : { *(.data*) } :data
}
""")
        for size_kib in (32, 64):
            size = size_kib * 1024
            # Use the same volatile vector transfer as the object regression.
            # Keep the entry freestanding so execution needs no runtime ABI.
            source = r"\3C" * 32768 + r"\96" * 32768
            before, contents, after = r"\5A" * 32, r"\CC" * size, r"\A5" * 32
            (work / "start.ll").write_text(f"""
target triple = "{triple}"
@src = global [65536 x i8] c"{source}", align 32
@output = global {{[32 x i8], [{size} x i8], [32 x i8]}}
  {{[32 x i8] c"{before}", [{size} x i8] c"{contents}", [32 x i8] c"{after}"}}, align 32

define void @_start() {{
  %v = load volatile <{size} x i8>, ptr @src, align 32
  store volatile <{size} x i8> %v, ptr getelementptr (i8, ptr @output, i64 32), align 32
  store volatile i32 21845, ptr inttoptr (i64 {0x10009000} to ptr)
  unreachable
}}
""")
            run([tools / "llc", f"-mtriple={triple}",
                 "-enable-all-vector-as-tilereg=true", "-filetype=obj",
                 "start.ll", "-o", "start.o"])
            run([tools / "ld.lld", "-m", "elf64llinxv5", "-e", "_start",
                 "-T", "copy.ld", "start.o", "-o", "copy.elf"])
            symbols = run([tools / "llvm-objdump", "-t", "copy.elf"])
            address = re.search(r"^([\da-f]+)\s+.*\soutput$", symbols, re.M)[1]
            payload = b"\x3c" * 32768
            if size_kib == 64:
                payload += b"\x96" * 32768
            expected = b"\x5a" * 32 + payload + b"\xa5" * 32
            dump = work / f"output-{size_kib}.bin"
            output = run([args.gfrun.resolve(), "-f", "copy.elf",
                          "--test-finisher", "true", "--dump-memory",
                          f"0x{address}:{len(expected)}:{dump}"])
            if "experimental_test_finisher_stop" not in output:
                raise RuntimeError(output)
            actual = dump.read_bytes()
            if len(actual) != len(expected):
                raise AssertionError(f"{size_kib} KiB copy produced a short dump")
            for offset, (got, want) in enumerate(zip(actual, expected), -32):
                if got != want:
                    raise AssertionError(
                        f"{size_kib} KiB copy at dst[{offset}]: "
                        f"got {got:#04x}, expected {want:#04x}")
            print(f"PASS: {size_kib} KiB copy and both canaries")


if __name__ == "__main__":
    main()
