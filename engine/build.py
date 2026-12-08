"""Build the pinned CRForge runtime and verify the generated game tables."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from .runtime import ENGINE, LOCK, distribution_path, tree_digest, verify_tables


def build(output, *, source, assets=None, tables=None, offline=False):
    output = output.expanduser().resolve()
    if output.exists():
        raise FileExistsError(f'Choose a new CRForge runtime directory: {output}')
    if tables is not None:
        verify_tables(tables)
    patch = ENGINE / 'patches/moonlight.patch'
    if hashlib.sha256(patch.read_bytes()).hexdigest() != LOCK['patch_sha256']:
        raise ValueError('CRForge bridge patch differs from engine/assets.lock.json')
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix='.crforge-build-', dir=output.parent) as temporary:
        scratch = Path(temporary)
        checkout, runtime = scratch / 'source', scratch / 'runtime'
        commit = LOCK['source_commit']
        subprocess.run(['git', 'init', '--quiet', str(checkout)], check=True)
        subprocess.run(['git', 'fetch', '--quiet', '--depth=1', source, commit], cwd=checkout, check=True)
        subprocess.run(['git', 'checkout', '--quiet', '--detach', commit], cwd=checkout, check=True)
        subprocess.run(['git', 'apply', str(patch)], cwd=checkout, check=True)
        cache = scratch / 'cache'
        gradle = ['./gradlew', '--no-daemon', ':env:installDist',
                  f"-Pcrforge.dataVersion={LOCK['data_version']}", f'-Pcrforge.cache={cache}']
        if assets is not None:
            gradle.extend((':tables:dataVersionTables', f'-Pcrforge.assetSource={assets}'))
        if offline:
            gradle.append('--offline')
        subprocess.run(gradle, cwd=checkout, check=True)
        tables = tables or cache / 'tables' / LOCK['data_version']
        verify_tables(tables)

        shutil.copytree(checkout / 'env/build/install/env', runtime / 'env')
        shutil.copytree(checkout / 'python/crforge_env', runtime / 'python/crforge_env', ignore=shutil.ignore_patterns('__pycache__'))
        shutil.copytree(tables, runtime / 'tables')
        identity = {key: LOCK[key] for key in (
            'source_commit', 'patch_sha256', 'bridge_api_version', 'data_version', 'tables_sha256', 'java_major'
        )}
        identity['digests'] = {folder: tree_digest(runtime / folder) for folder in ('env/lib', 'python/crforge_env')}
        (runtime / 'build.json').write_text(json.dumps(identity, indent=2) + '\n', encoding='utf-8')
        runtime.rename(output)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=distribution_path())
    parser.add_argument('--source', default=LOCK['source_url'], help='Remote URL or local upstream Git checkout')
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--assets', help='CRForge asset source URI or cdn')
    source.add_argument('--tables', type=Path, help='Prebuilt game tables matching the pinned digest')
    parser.add_argument('--offline', action='store_true', help='Use already cached Gradle dependencies')
    args = parser.parse_args()
    print(build(args.output, source=args.source, assets=args.assets, tables=args.tables, offline=args.offline))


if __name__ == '__main__':
    main()
