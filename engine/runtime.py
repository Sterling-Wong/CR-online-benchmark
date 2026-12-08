"""Resolve and verify the local CRForge runtime before starting its JVM."""

from functools import lru_cache
import hashlib
import json
import os
from pathlib import Path
import sys


ENGINE = Path(__file__).resolve().parent
ROOT = ENGINE.parent
LOCK = json.loads((ENGINE / 'assets.lock.json').read_bytes())
DATA_VERSION = LOCK['data_version']
CONTENT_SHA = LOCK['content_sha']
BRIDGE_API_VERSION = LOCK['bridge_api_version']


def tree_digest(folder):
    """Hash relative names and individual file SHA-256 values in sorted order."""
    digest = hashlib.sha256()
    files = sorted(path for path in folder.rglob('*') if path.is_file() and '__pycache__' not in path.parts)
    if not files:
        raise FileNotFoundError(f'Missing runtime files under {folder}')
    for path in files:
        relative = path.relative_to(folder).as_posix()
        file_hash = hashlib.sha256(path.read_bytes()).hexdigest()
        digest.update(f'{relative}\t{file_hash}\n'.encode('utf-8'))
    return digest.hexdigest()


def distribution_path():
    return Path(os.environ.get('CR_ARENA_CRFORGE_RUNTIME') or ROOT / '.runtime/crforge').expanduser().resolve()


def verify_tables(tables):
    digest = tree_digest(tables)
    if digest != LOCK['tables_sha256']:
        raise ValueError(f'CRForge tables digest mismatch at {tables}: {digest}')
    return digest


@lru_cache(maxsize=2)
def runtime_identity(distribution):
    try:
        identity = json.loads((distribution / 'build.json').read_bytes())
    except FileNotFoundError as error:
        raise FileNotFoundError(f'CRForge runtime missing at {distribution}. Run python -m engine.build.') from error
    expected = {key: LOCK[key] for key in (
        'source_commit', 'patch_sha256', 'bridge_api_version', 'data_version', 'tables_sha256', 'java_major'
    )}
    if any(identity.get(key) != value for key, value in expected.items()):
        raise ValueError('CRForge runtime build identity differs from engine/assets.lock.json')
    verify_tables(distribution / 'tables')
    for folder in ('env/lib', 'python/crforge_env'):
        if identity.get('digests', {}).get(folder) != tree_digest(distribution / folder):
            raise ValueError(f'CRForge runtime file digest mismatch in {folder}')
    return identity


def tables_path():
    distribution = distribution_path()
    runtime_identity(distribution)
    return distribution / 'tables'


def env_path():
    distribution = distribution_path()
    runtime_identity(distribution)
    return distribution / 'env'


@lru_cache(maxsize=1)
def validate_bridge(install):
    python_path = install.parent / 'python'
    sys.path.insert(0, str(python_path))
    from crforge_env import _jvm

    if not Path(_jvm.__file__).resolve().is_relative_to(python_path):
        raise RuntimeError('A CRForge Python package outside the pinned runtime has already been imported')
    _jvm.start(install)
    system = _jvm.java_class('java.lang.Runtime')
    if system.version().feature() != LOCK['java_major']:
        raise RuntimeError(f"CRForge requires Java {LOCK['java_major']}")
    ladder = _jvm.java_class('org.crforge.env.LadderEnv')
    if getattr(ladder, 'moonlightApiVersion', lambda: None)() != BRIDGE_API_VERSION:
        raise RuntimeError(f'CRForge Java bridge API {BRIDGE_API_VERSION} required')


def check_version(version, sha):
    if (version, sha) != (DATA_VERSION, CONTENT_SHA):
        raise ValueError(f'CRForge requires {DATA_VERSION} / {CONTENT_SHA}, got {version} / {sha}')
