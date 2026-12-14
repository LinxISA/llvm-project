#!/usr/bin/env python3
"""Build the default one-level suite list and check the ELF/diss pairs."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys


# Several upstream suites continue after failed subprocesses. Record failures
# separately, even if a later successful command is the suite's exit status.
RUN_SUITE = r'''
make() {
  local status=0
  # Also request disassembly for variants whose upstream command omits it.
  command make -f Makefile -f "$ONE_LEVEL_CHECK_MK" "$@" one-level-ci-check || status=$?
  if (( status != 0 )); then
    printf '[build/disassembly] make exit %s: %s\n' "$status" "$*" >> "$ONE_LEVEL_FAILURES"
  fi
  return "$status"
}
python3() {
  local status=0
  command python3 "$@" || status=$?
  if (( status != 0 )); then
    printf '[data generation] python3 exit %s: %s\n' "$status" "$*" >> "$ONE_LEVEL_FAILURES"
  fi
  return "$status"
}
export -f make python3
exec bash ./compile.all
'''


def default_suites(driver):
    pattern = re.compile(
        r'(?:(GEN_GOLDEN=0)\s+)?compile_operator\s+'
        r'"\$REPO_ROOT/test/([\w/-]+)"\s+"[\w/-]+"\s*'
    )
    suites = {}
    for line in driver.read_text().splitlines():
        line = line.strip()
        if not re.match(r'(?:[^#]*\s)?compile_operator\s', line):
            continue
        match = pattern.fullmatch(line)
        if not match:
            raise ValueError(f'Unrecognized default suite declaration: {line}')
        no_golden, suite = match.groups()
        if suite in suites or not suite.startswith(('kernel/', 'solution/')):
            raise ValueError(f'Unexpected default suite: {suite}')
        suites[suite] = bool(no_golden)
    if not suites:
        raise ValueError('The one-level driver declares no default suites')
    return suites


def check_elf(elf):
    with elf.open('rb') as stream:
        header = stream.read(64)
    return (len(header) == 64 and header[:7] == b'\x7fELF\x02\x01\x01'
            and int.from_bytes(header[16:18], 'little') in (2, 3)
            and int.from_bytes(header[18:20], 'little') == 0xe9)


def main(root, evidence):
    suites = default_suites(root / 'compile_all.sh')
    output = root / 'output'
    if any(output.rglob('*.elf')):
        raise ValueError(f'Expected a fresh one-level output directory: {output}')
    results = []
    seen = set()
    evidence.mkdir(parents=True, exist_ok=True)
    check_makefile = evidence / 'check-artifacts.mk'
    check_makefile.write_text(
        '.PHONY: one-level-ci-check\n'
        'one-level-ci-check: diss\n'
        '\t@test -n "$(TARGET)" && test -s "$(TARGET)" || '
        '{ printf "[ELF] Missing or empty ELF: %s\\n" "$(TARGET)" >> "$$ONE_LEVEL_FAILURES"; exit 1; }\n'
        '\t@test -s "$(TARGET).diss" || '
        '{ printf "[disassembly] Missing or empty disassembly: %s\\n" "$(TARGET).diss" '
        '>> "$$ONE_LEVEL_FAILURES"; exit 1; }\n'
    )
    for suite, no_golden in suites.items():
        logs = evidence / suite
        logs.mkdir(parents=True, exist_ok=True)
        failures = logs / 'failed-commands.txt'
        failures.write_text('')
        env = dict(os.environ, ONE_LEVEL_FAILURES=str(failures),
                   ONE_LEVEL_CHECK_MK=str(check_makefile))
        if no_golden:
            env['GEN_GOLDEN'] = '0'
        directory = root / 'test' / suite
        status = None
        if (directory / 'compile.all').is_file():
            with (logs / 'build.log').open('w') as log:
                status = subprocess.run(['bash', '-c', RUN_SUITE], cwd=directory,
                                        env=env, stdout=log, stderr=subprocess.STDOUT).returncode

        existing = set(output.rglob('*.elf'))
        produced = sorted(existing - seen)
        seen = existing
        bad_elfs = [str(elf.relative_to(root)) for elf in produced if not check_elf(elf)]
        bad_diss = []
        for elf in produced:
            diss = elf.with_suffix('.elf.diss')
            if not diss.is_file() or not diss.stat().st_size:
                bad_diss.append(str(diss.relative_to(root)))
        failed = failures.read_text().splitlines()
        passed = status == 0 and bool(produced) and not (bad_elfs or bad_diss or failed)
        record = {
            'suite': suite,
            'state': 'PASS' if passed else 'FAIL',
            'exit_status': status,
            'elfs': [str(elf.relative_to(root)) for elf in produced],
            'invalid_elfs': bad_elfs,
            'missing_or_empty_disassembly': bad_diss,
            'failed_commands': failed,
        }
        results.append(record)
        print(f'{record["state"]}: {suite} ({len(produced)} ELF files)', flush=True)
        if not passed:
            reasons = failed.copy()
            if status is None:
                reasons.append('[suite] Missing compile.all')
            elif status != 0:
                reasons.append(f'[suite] compile.all exited with status {status}')
            if status is not None and not produced:
                reasons.append('[ELF] Suite produced no new ELF files')
            reasons.extend(f'[ELF] Invalid Linx ELF header: {elf}' for elf in bad_elfs)
            reasons.extend(f'[disassembly] Missing or empty disassembly: {diss}' for diss in bad_diss)
            for reason in dict.fromkeys(reasons):
                print(f'  FAIL {suite}: {reason}', flush=True)
            if status is not None:
                print(f'  Build log: one-level/{suite}/build.log (bench evidence)', flush=True)
        (evidence / 'result.json').write_text(json.dumps(results, indent=2) + '\n')
    return 0 if all(result['state'] == 'PASS' for result in results) else 1


if __name__ == '__main__':
    try:
        sys.exit(main(*(Path(path).resolve() for path in sys.argv[1:])))
    except (OSError, ValueError) as error:
        sys.exit(str(error))
