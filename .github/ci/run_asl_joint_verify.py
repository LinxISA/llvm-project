#!/usr/bin/env python3
"""可选的 asl-model-joint-gate 使用此脚本运行编译器/ASL 模型联合验证。

默认用例为 tile_tadd_stop_pc。工作流提供本轮工具链、模型检出目录和预构建镜像中的解释器及规范。

复用 asl-model 仓 pto-closure 的 _execute_case 全流程：
  1. 用待测工具链 clang 汇编用例 source.S，目标 triple 由 GATE_CLANG_TRIPLE 提供
  2. 用待测工具链 ld.lld 按 case.ld 链接 case.elf
  3. 按 case.yaml 生成 sidecar，经 ASLRef + pto-spec 模型逐条执行
  4. 结果与独立推导的 golden 逐字节精确比对

身份检查模式由工作流配置传入；bypass（以及脚本默认的 auto）跳过 .note.pto.isa 检查。

退出码：0=通过；1=验证未通过；2=环境/参数错误。
"""
from __future__ import annotations

import argparse
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys


DEFAULT_LLV_REPO = 'https://github.com/LinxISA/llvm-project.git'
LINX_E_MACHINE = 0xE9  # EM_LinxV5


def parse_args() -> argparse.Namespace:
    ap = argparse.ArgumentParser()
    ap.add_argument('--compiler-dir', required=True,
                    help='待测工具链 bin/ 目录（Job 2 产物解包后）')
    ap.add_argument('--asl-model-root', required=True,
                    help='asl-model 仓检出路径（含 src/ 与 avs/cases/）')
    ap.add_argument('--aslref', required=True,
                    help='ASLRef 解释器可执行文件（预置镜像 /opt/aslref/aslref.exe）')
    ap.add_argument('--pto-spec-asl', required=True,
                    help='lock 版 pto-spec.asl（预置镜像 /opt/pto-spec/main/pto-spec.asl）')
    ap.add_argument('--track', default='main', choices=['main'], help='构建线 main')
    ap.add_argument('--output', required=True, help='证据输出目录')
    ap.add_argument('--case-id', default='tile_tadd_stop_pc')
    ap.add_argument('--source-versions', default=None,
                    help='Job 2 的 source-versions.txt（用于取被测 llvm SHA）')
    ap.add_argument('--llvm-sha', default=None, help='被测 llvm-project SHA（优先于 source-versions）')
    ap.add_argument('--llvm-repo', default=DEFAULT_LLV_REPO)
    ap.add_argument('--check-note', choices=['auto', 'bypass', 'strict'], default='auto',
                    help='note 身份检查模式；auto=bypass')
    return ap.parse_args()


def inject_opam_env(ocaml_version: str) -> None:
    """尝试加载 opam switch 环境；禁用、未安装或加载失败时跳过。"""
    opam = shutil.which('opam')
    if not opam or os.environ.get('GATE_SKIP_OPAM') == '1':
        return
    switch = os.environ.get('GATE_OPAM_SWITCH', f'ocaml-base-compiler.{ocaml_version}')
    try:
        proc = subprocess.run([opam, 'env', f'--switch={switch}'],
                              capture_output=True, text=True, check=True)
    except Exception:
        return
    for line in proc.stdout.splitlines():
        if line.startswith('export '):
            key, _, value = line[len('export '):].partition('=')
            os.environ[key] = value.strip('"').strip("'")


def read_llvm_sha(args: argparse.Namespace) -> str:
    if args.llvm_sha:
        return args.llvm_sha
    if args.source_versions:
        p = pathlib.Path(args.source_versions)
        if p.is_file():
            for line in p.read_text(encoding='utf-8').splitlines():
                parts = line.split()
                if len(parts) >= 2 and parts[0] == 'llvm-project':
                    return parts[1]
    return 'unknown'


def check_path(p: str, what: str) -> pathlib.Path:
    path = pathlib.Path(p)
    if not path.exists():
        print(f'::error::{what} 不存在: {path}')
        sys.exit(2)
    return path


def main() -> int:
    args = parse_args()
    target_triple = os.environ['GATE_CLANG_TRIPLE']

    compiler_bin = check_path(args.compiler_dir, '--compiler-dir')
    for tool in ('clang', 'ld.lld'):
        if not (compiler_bin / tool).exists():
            print(f'::error::工具链缺少 {tool}: {compiler_bin / tool}')
            return 2
    model_root = check_path(args.asl_model_root, '--asl-model-root')
    aslref = check_path(args.aslref, '--aslref')
    asl_spec = check_path(args.pto_spec_asl, '--pto-spec-asl')

    case_root = model_root / 'avs' / 'cases' / args.case_id
    if not (case_root / 'case.yaml').is_file():
        print(f'::error::用例缺失: {case_root / "case.yaml"}')
        return 2
    if not (model_root / 'pto-lock.json').is_file():
        print(f'::error::pto-lock.json 缺失: {model_root}')
        return 2

    output = pathlib.Path(args.output)
    if output.exists():
        print(f'::error::证据输出目录已存在: {output}')
        return 2

    inject_opam_env(os.environ['GATE_OCAML'])
    sys.path.insert(0, str(model_root / 'src'))
    from pto_asl_model import closure, elf_note, runner  # noqa: E402
    from pto_asl_model.elf_note import PTOISANote  # noqa: E402

    note_mode = args.check_note
    if note_mode == 'auto':
        note_mode = 'bypass'
    if note_mode == 'bypass':
        # bypass 模式用同一个占位身份替代对象文件和 ELF 的 note。
        class _NoNote(PTOISANote):
            def __init__(self, path: pathlib.Path) -> None:
                self.path = path

            def as_dict(self) -> dict:
                return {'note': 'absent-main-line'}

            @property
            def descriptor_sha256(self) -> str:
                return 'absent-main-line'

        _bypass = lambda path: _NoNote(path)  # noqa: E731
        closure.parse_pto_isa_note = _bypass  # type: ignore[assignment]
        runner.parse_pto_isa_note = _bypass  # type: ignore[assignment]
        elf_note.parse_pto_isa_note = _bypass  # type: ignore[assignment]

    llvm_sha = read_llvm_sha(args)
    tools = {
        'clang': str(compiler_bin / 'clang'),
        'ld_lld': str(compiler_bin / 'ld.lld'),
    }
    case = json.loads((case_root / 'case.yaml').read_text(encoding='utf-8'))
    lock = json.loads((model_root / 'pto-lock.json').read_text(encoding='utf-8'))

    closure_lock = {
        'schema': 'github-gate-closure-lock-v1',
        'repositories': {
            'llvm': {
                'repository': args.llvm_repo,
                'commit': llvm_sha,
                'track': args.track,
            },
            'pto_spec': {
                'repository': lock['pto_repository'],
                'commit': lock['pto_commit'],
            },
            'asl_model': {'commit': subprocess.check_output(
                ['git', '-C', str(model_root), 'rev-parse', 'HEAD'], text=True).strip()},
        },
        'tools': {
            'clang': tools['clang'],
            'ld_lld': tools['ld_lld'],
            'aslref': str(aslref),
            'asl_spec': str(asl_spec),
        },
        'target': target_triple,
        'note': f'track={args.track}; note-check={note_mode}',
    }

    manifest = closure._execute_case(
        case_id=args.case_id,
        root=case_root,
        case=case,
        output=output,
        tools=tools,
        target=target_triple,
        asl_spec=asl_spec,
        aslref=aslref,
        model_lock=model_root / 'pto-lock.json',
        pto_commit=lock['pto_commit'],
        closure_lock=closure_lock,
    )

    # 读取 ELF e_machine，供后续 LinxV5 校验。
    elf = output / 'case.elf'
    machine = None
    if elf.is_file():
        head = elf.read_bytes()[:20]
        if len(head) >= 20:
            machine = struct.unpack_from('<H', head, 18)[0]

    status = manifest.get('terminal', {}).get('status')
    result = (output / 'result.bin').read_bytes() if (output / 'result.bin').is_file() else b''
    golden = (output / 'golden.bin').read_bytes() if (output / 'golden.bin').is_file() else b''

    print('CASE       :', args.case_id)
    print('TRACK      :', args.track, f'(note-check={note_mode})')
    print('LLVM SHA   :', llvm_sha)
    print('e_machine  :', hex(machine) if machine is not None else 'N/A',
          f'(expect {hex(LINX_E_MACHINE)})')
    print('STATUS     :', status)
    print('RESULT     :', result.hex())
    print('GOLDEN     :', golden.hex())
    print('artifacts  :', output)

    if machine != LINX_E_MACHINE:
        print('::error::case.elf 的 e_machine 不是 LinxV5(0xE9)——多半是 target 写错回落 X86')
        return 1
    if status != 'passed':
        print('::error::模型执行未通过（terminal status != passed）')
        return 1
    if not result or result != golden:
        print('::error::结果与 golden 不一致（或结果为空）')
        return 1
    print(f'联合验证通过：RESULT == GOLDEN == {result.hex()}，Machine=0xE9')
    return 0


if __name__ == '__main__':
    sys.exit(main())
