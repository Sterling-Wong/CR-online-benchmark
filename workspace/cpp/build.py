"""Build a C++20 bot.cpp package using the same compiler settings as the referee."""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path
from uuid import uuid4

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from referee import packages
from referee.compiler import COMPILER_TAG, BuildFault, compile_bot, compiler_identity


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="directory with bot.cpp and optional headers")
    parser.add_argument("--output", type=Path, required=True, help="output executable path")
    parser.add_argument("--local", action="store_true", help="use host g++ for trusted code")
    parser.add_argument("--compiler-image", default=COMPILER_TAG)
    args = parser.parse_args(argv)

    try:
        files = packages.directory(args.package)
        packages.check_files({name: len(data) for name, data in files.items()}, "code")
        if "bot.cpp" not in files:
            raise ValueError("package must contain bot.cpp")
        compiler = compiler_identity(local=args.local, image=args.compiler_image)
    except (ValueError, RuntimeError, OSError, subprocess.SubprocessError) as exc:
        parser.error(str(exc))

    with tempfile.TemporaryDirectory(prefix="crbench-package-") as folder:
        source, diagnostics = Path(folder) / "source", Path(folder) / "compile.log"
        packages.materialize(files, source)
        try:
            compile_bot(source, args.output, compiler=compiler, local=args.local,
                        name=f"crbench-build-{uuid4().hex}", diagnostics=diagnostics)
        except BuildFault as exc:
            print(exc.code, file=sys.stderr)
            return 1
        finally:
            if diagnostics.exists():
                sys.stderr.write(diagnostics.read_text(errors="replace"))
    print(args.output)
    return 0


if __name__ == "__main__":
    sys.exit(main())
