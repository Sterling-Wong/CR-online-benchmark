"""Store finals inputs in a Release, then regenerate every Pages document with trusted code."""
import argparse
from html import escape
import json
from pathlib import Path
import re
import shutil
from tempfile import TemporaryDirectory
from zipfile import ZipFile, ZIP_DEFLATED

from . import finals, history, records, replay


def pack(plan_path, runtime, output):
    plan = finals._read_plan(plan_path)
    rows = finals._completed(plan, runtime)
    if plan["status"] != "scheduled" or len(rows) != len(plan["games"]):
        raise ValueError("a complete scheduled finals event is required")
    with ZipFile(output, "w", compression=ZIP_DEFLATED, compresslevel=1) as archive:
        archive.write(plan_path, "plan.json")
        for receipt in rows.values():
            mid = receipt["match_id"]
            folder = runtime / "matches" / mid
            archive.write(folder / "receipt.json", f"matches/{mid}/receipt.json")
            if receipt["spec"]["replay_public"] and "replay" in receipt:
                archive.writestr(f"matches/{mid}/{replay.FILE}", replay.replay_bytes(folder / replay.FILE, receipt))


def restore(bundle, site):
    """Accept data members only. Use the same receipt, plan and replay checks as local publishing."""
    with TemporaryDirectory() as tmp, ZipFile(bundle) as archive:
        runtime = Path(tmp)
        names = set()
        total = 0
        for item in archive.infolist():
            name = item.filename
            if name == "plan.json":
                limit = 16 << 20
            elif re.fullmatch(r"matches/[0-9a-f]{64}/(receipt\.json|replay\.json\.gz)", name):
                limit = history.MEMBER_LIMITS[name.rsplit("/", 1)[-1]]
            else:
                raise ValueError("unexpected finals data member")
            total += item.file_size
            if name in names or item.file_size > limit or total > 2 << 30:
                raise ValueError("oversize or duplicate finals data member")
            names.add(name)
            target = runtime / name
            target.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(item) as src, target.open("wb") as dest:
                shutil.copyfileobj(src, dest)
        plan = finals._read_plan(runtime / "plan.json")
        season, event = plan["season"], plan["event"]
        if (season not in finals.ROSTER_SIZE or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}", event)
                or bundle.name != f"{season}-{event}.zip"):
            raise ValueError("finals Release name differs from plan")
        finals.publish(plan, runtime, site / season / event)


def index(site):
    items = []
    for path in sorted(site.glob("*/*/matrix.json"), reverse=True):
        plan = json.loads(path.read_bytes())["plan"]
        label = escape(f"{plan['season']} · {plan['event']} · {len(plan['games'])} 局")
        href = escape(path.with_name("index.html").relative_to(site).as_posix(), quote=True)
        items.append(f'<li><a href="{href}">{label}</a></li>')
    content = "<ul>" + "".join(items) + "</ul>" if items else "<p>首场决赛完成后，互克矩阵和精选回放将在此发布。</p>"
    records.atomic(site / "index.html", (
        '<!doctype html><html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" '
        'content="width=device-width, initial-scale=1"><title>赛季决赛</title>'
        '<a href="../">返回竞技场</a><h1>赛季决赛</h1>' + content + "</html>\n").encode(), public=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    make = sub.add_parser("pack")
    for name in ("plan", "runtime", "output"):
        make.add_argument("--" + name, type=Path, required=True)
    for name in ("restore", "index"):
        cmd = sub.add_parser(name)
        cmd.add_argument("--site", type=Path, required=True)
        if name == "restore":
            cmd.add_argument("--bundle", type=Path, required=True)
    args = parser.parse_args()
    if args.command == "pack":
        pack(args.plan, args.runtime, args.output)
    elif args.command == "restore":
        restore(args.bundle, args.site)
    else:
        index(args.site)


if __name__ == "__main__":
    main()
