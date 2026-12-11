#!/usr/bin/env python3
"""Validate the TADD ELF built by gfrun-main and the single-PE model result."""
import hashlib
import json
import os
from pathlib import Path
import re
import sys


def check_artifact(root):
    manifest = json.loads((root / 'case-manifest.json').read_text())
    expected = {
        'track': 'main', 'bench_ref': os.environ['BENCH_REF'],
        'bench_sha': os.environ['EXPECTED_BENCH_SHA'],
        'llvm_sha': os.environ['PR_SHA'], 'package_sha256': os.environ['PACKAGE_SHA'],
        'stage': 'complete', 'exit_status': 0,
    }
    for key, value in expected.items():
        if manifest.get(key) != value:
            raise ValueError(f'Bench manifest mismatch: {key}')
    versions = (root / 'source-versions.txt').read_text().splitlines()
    for repo, variable in [('llvm-project', 'PR_SHA'), ('linx-toolchain-build', 'TCB_SHA')]:
        if f'{repo} {os.environ[variable]}' not in versions:
            raise ValueError(f'Bench source version mismatch: {repo}')
    relative = 'tadd/tadd_fp32_16x16.elf'
    elf = root / relative
    data = elf.read_bytes()
    if hashlib.sha256(data).hexdigest() != manifest['files'][relative]:
        raise ValueError('TADD ELF checksum mismatch')
    if (len(data) < 64 or data[:7] != b'\x7fELF\x02\x01\x01'
            or int.from_bytes(data[16:18], 'little') not in (2, 3)
            or int.from_bytes(data[18:20], 'little') != 0xe9):
        raise ValueError('Expected LinxV5 ELF64 executable')
    if b'ssm_hosted_note' in data or b'.note.ssm.pto' in data:
        raise ValueError('Expected the single-PE baremetal TADD case')
    print(elf.resolve())


def check_result(log_path, status):
    log = log_path.read_text(errors='replace')
    if status != 0:
        raise ValueError(f'gfrun exit code {status}')
    if re.search(r'illegal instruction|assertion failed|deadlock detected', log, re.I):
        raise ValueError('gfrun reported an execution error')
    results = re.findall(r'Success to Reach the End of Benchmark!\s+R2\s*=\s*(?:0[xX])?([0-9a-fA-F]+)\b', log)
    if not results or any(int(value, 16) != 0 for value in results):
        raise ValueError('Missing successful completion with R2=0, or nonzero R2')
    print('PASS: TADD completed with R2=0')


if __name__ == '__main__':
    try:
        if sys.argv[1] == 'artifact':
            check_artifact(Path(sys.argv[2]))
        elif sys.argv[1] == 'result':
            check_result(Path(sys.argv[2]), int(sys.argv[3]))
        else:
            raise ValueError('Expected artifact or result')
    except (OSError, KeyError, ValueError) as error:
        sys.exit(f'FAIL: {error}')
