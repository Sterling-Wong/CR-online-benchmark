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
    content = (
        '<ul class="finals-list">' + "".join(items) + "</ul>"
        if items else
        '<p class="empty">首场决赛完成后，互克矩阵和精选回放将在此发布。</p>'
    )
    style = (
        ":root{color-scheme:dark;font:15px/1.6 'Noto Sans SC',system-ui,sans-serif;color:#f3f7ff;background:#091326}"
        "body{margin:0;min-height:100dvh;padding:32px 16px;background:radial-gradient(ellipse 80% 50% at 50% -10%,rgba(39,106,228,.28),transparent 65%),#091326}"
        ".wrap{max-width:860px;margin:auto;padding:28px;border-radius:20px;border:1px solid #2a477c;background:linear-gradient(180deg,#16294e,#112140);box-shadow:0 12px 32px rgba(3,9,24,.5)}"
        ".back{display:inline-flex;align-items:center;gap:6px;padding:6px 12px;border-radius:9px;background:#1a315e;border:1px solid #355896;color:#80c2ff;font-weight:700;text-decoration:none;font-size:13px}"
        ".back:hover{color:#fff2a6;border-color:#ffca28}"
        "h1{margin:16px 0 12px;font-size:28px;color:#fff2a6;text-shadow:0 3px 0 #071329}"
        ".empty{color:#84a2d0;padding:18px;border-radius:12px;background:#0d1931;border:1px dashed #2a477c}"
        ".finals-list{list-style:none;padding:0;margin:16px 0 0;display:grid;gap:10px}"
        ".finals-list a{display:block;padding:14px 16px;border-radius:12px;background:#0d1931;border:1px solid #2a477c;color:#f3f7ff;font-weight:800;text-decoration:none}"
        ".finals-list a:hover{border-color:#ffca28;color:#fff2a6;background:#15284c}"
    )
    records.atomic(site / "index.html", (
        '<!doctype html><html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" '
        f'content="width=device-width, initial-scale=1"><title>赛季决赛 · CR Online Benchmark</title><style>{style}</style>'
        f'<main class="wrap"><a class="back" href="../">← 返回竞技场</a><h1>🏆 赛季决赛</h1>{content}</main></html>\n'
    ).encode(), public=True)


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
