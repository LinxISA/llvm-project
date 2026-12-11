#!/usr/bin/env python3
"""Read the version manifest and emit values for shell and workflow consumers."""

import argparse
import json
import os
from pathlib import Path
import re
import sys


MANIFEST = Path(os.environ.get('CI_VERSIONS_FILE') or '/home/llvm-gate/config/versions.json')
COMPONENTS = ('musl', 'jemalloc', 'linux-linxisa', 'Linx-TileOP-API')


def value(mapping, key, pattern=r'[^\s\x00-\x1f\x7f]+'):
    result = mapping[key]
    if not isinstance(result, str) or not re.fullmatch(pattern, result):
        raise ValueError(f'invalid {key}: {result!r}')
    return result


def commit(mapping, key='commit'):
    return value(mapping, key, r'[0-9a-f]{40}')


def load():
    config = json.loads(MANIFEST.read_text(encoding='utf-8'))
    if config['schema_version'] != 1:
        raise ValueError('unsupported schema_version')
    common = config['common']
    model = common['superscalar_model']
    value(model, 'repository', r'https://[^\s\x00-\x1f\x7f]+')
    asl = common['asl']
    for key in ('model_commit', 'spec_commit', 'aslref_commit'):
        commit(asl, key)
    value(asl, 'architecture_version', r'\d+\.\d+\.\d+')
    environment = common['ci_environment']
    value(environment, 'base_image')
    value(environment, 'image_name', r'[a-z0-9]+(?:[._-][a-z0-9]+)*')
    value(environment, 'image_tag', r'[A-Za-z0-9_][A-Za-z0-9_.-]{0,127}')
    for key in ('ocaml', 'dune', 'menhir', 'ocamlfind', 'zarith'):
        value(environment, key, r'[0-9][0-9A-Za-z.+~-]*')
    value(common, 'with_target')
    value(common, 'clang_triple')
    track = config['tracks']['main']
    build = track['toolchain_build']
    value(build, 'branch')
    components = track['components']
    if build['commit'] is None:
        if not set(components).issubset(COMPONENTS):
            raise ValueError('main: unknown component pin')
    else:
        commit(build)
        if set(components) != set(COMPONENTS):
            raise ValueError(f'main: expected pins for {", ".join(COMPONENTS)}')
    for component in components.values():
        value(component, 'branch')
        commit(component)
    value(track['supernpubench'], 'ref')
    if track['supernpubench'].get('commit') is not None:
        commit(track['supernpubench'])
    value(track, 'note_check', r'bypass|strict')
    value(track['superscalar_model'], 'branch')
    if track['superscalar_model'].get('commit') is not None:
        commit(track['superscalar_model'])
    return config


def emit(outputs):
    lines = ''.join(f'{key}={val}\n' for key, val in outputs.items())
    sys.stdout.write(lines)
    if output := os.environ.get('GITHUB_OUTPUT'):
        with open(output, 'a', encoding='utf-8') as stream:
            stream.write(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('track', 'pins', 'model', 'image'))
    parser.add_argument('track', nargs='?', choices=('main',))
    args = parser.parse_args()
    if args.mode in ('track', 'pins') and args.track is None:
        parser.error(f'{args.mode} requires a track')
    if args.mode == 'image' and args.track is not None:
        parser.error('image does not accept a track')
    config = load()
    common = config['common']
    asl = common['asl']
    environment = common['ci_environment']
    if args.mode == 'model':
        model = common['superscalar_model']
        track_model = config['tracks']['main']['superscalar_model']
        ref = track_model.get('commit') or 'refs/heads/' + track_model['branch']
        print(ref, model['repository'])
        return
    if args.mode == 'image':
        emit({
            'image-name': environment['image_name'],
            'image-tag': environment['image_tag'],
            'base-image': environment['base_image'],
            'asl-model-sha': asl['model_commit'],
            'pto-spec-sha': asl['spec_commit'],
            'aslref-sha': asl['aslref_commit'],
            **{key: environment[key] for key in ('ocaml', 'dune', 'menhir', 'ocamlfind', 'zarith')},
        })
        return
    track = config['tracks'][args.track]
    build = track['toolchain_build']
    if args.mode == 'pins':
        if build['commit'] is not None:
            print('linx-toolchain-build', build['branch'], build['commit'])
        for name, pin in track['components'].items():
            print(name, pin['branch'], pin['commit'])
        return
    owner = os.environ.get('GITHUB_REPOSITORY_OWNER', '').lower()
    registry_owner = 'yuzhuohao' if owner == 'yuzhuohao' else 'linxisa'
    bench = track['supernpubench']
    emit({
        'track': args.track,
        'tcb-branch': build['branch'],
        'bench-ref': bench['ref'],
        'bench-sha': bench.get('commit') or '',
        'asl-model-sha': asl['model_commit'],
        'pto-spec-sha': asl['spec_commit'],
        'aslref-sha': asl['aslref_commit'],
        'asl-architecture': asl['architecture_version'],
        'ci-image': f'ghcr.io/{registry_owner}/{environment["image_name"]}:{environment["image_tag"]}',
        'note-check': track['note_check'],
        'with-target': common['with_target'],
        'clang-triple': common['clang_triple'],
        'ocaml': environment['ocaml'],
    })


if __name__ == '__main__':
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError) as error:
        sys.exit(f'{MANIFEST}: {error}')
