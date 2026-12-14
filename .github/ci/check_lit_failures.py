#!/usr/bin/env python3
"""Check coverage and report all failures from this llvm-lit run."""

import argparse
import json
from pathlib import Path
import sys


FAILURE_CODES = {'FAIL', 'UNRESOLVED', 'TIMEOUT', 'XPASS'}
RESULT_CODES = FAILURE_CODES | {'PASS', 'XFAIL', 'FLAKYPASS', 'UNSUPPORTED'}


def check_report(args):
    discovered = args.discovered.read_text(encoding='utf-8').splitlines()
    tests = json.loads(args.report.read_text(encoding='utf-8'))['tests']
    results = {}
    for test in tests:
        name, code = test['name'], test['code']
        if not isinstance(name, str) or name in results or code not in RESULT_CODES:
            raise ValueError(f'invalid or duplicate lit result: {name!r} {code!r}')
        results[name] = code

    failures = sorted((name, code) for name, code in results.items() if code in FAILURE_CODES)
    for name, code in failures:
        print(f'{code}: {name}')
    print(f'lit: {len(results)} results, {len(failures)} failures')

    expected = set(discovered)
    if not expected or len(expected) != len(discovered) or results.keys() != expected:
        raise ValueError(f'lit report does not match discovery; missing={sorted(expected - results.keys())!r}, '
                         f'extra={sorted(results.keys() - expected)!r}')
    if args.lit_status not in (0, 1):
        raise ValueError(f'lit infrastructure failure, exit status {args.lit_status}')
    if bool(failures) != bool(args.lit_status):
        raise ValueError('lit exit status disagrees with report')
    return args.lit_status


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--report', required=True, type=Path)
    parser.add_argument('--discovered', required=True, type=Path)
    parser.add_argument('--lit-status', required=True, type=int)
    args = parser.parse_args()
    try:
        return check_report(args)
    except (OSError, ValueError, KeyError, TypeError) as error:
        print(f'::error::{error}')
        return 2


if __name__ == '__main__':
    sys.exit(main())
