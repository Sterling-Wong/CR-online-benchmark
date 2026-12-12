"""Validate manual dispatch parameters before constructing the hosted job matrix."""
import json
import os
import re

config = json.loads(os.environ["SETTINGS"])
if not isinstance(config, dict) or config.keys() - {"mode", "event", "pair", "shards", "only", "resume", "workers", "storage"}:
    raise ValueError("unknown S1 dispatch settings")
mode = config.get("mode", "pilot")
if mode not in ("pilot", "pair", "calibration", "smoke", "rehearsal", "official", "plan"):
    raise ValueError("unknown S1 mode")
event = config.get("event", "s1-cpp-validation-v1")
if not isinstance(event, str) or not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,63}", event):
    raise ValueError("invalid event ID")
count = config.get("shards", 1)
workers = config.get("workers", 2)
indices = config.get("only", list(range(count)) if type(count) is int and 1 <= count <= 256 else [])
if (type(count) is not int or not 1 <= count <= 256 or type(workers) is not int or not 1 <= workers <= 4
        or not isinstance(indices, list) or not indices or any(type(i) is not int or not 0 <= i < count for i in indices)
        or len(set(indices)) != len(indices) or (mode in ("plan", "pilot", "pair", "smoke") and count != 1)):
    raise ValueError("invalid workers or shard selection")
pair = config.get("pair", "expert/master")
if not isinstance(pair, str) or not re.fullmatch(r"[a-z0-9_]+/[a-z0-9_]+", pair):
    raise ValueError("invalid tuning pair")
resume = config.get("resume", [])
if not isinstance(resume, list) or any(type(r) is not int or r < 1 for r in resume):
    raise ValueError("resume must be a list of previous run IDs")
storage = config.get("storage", "log" if mode in ("pilot", "pair", "smoke", "plan") else "artifact")
if storage not in ("log", "artifact"):
    raise ValueError("storage must be log or artifact")
legs = ([("pair", "strong/expert"), ("pair", "expert/master"),
         ("pair", "expert/moonlight_ppo_basic_128"), ("pair", "master/moonlight_ppo_basic_128"),
         ("smoke", "")] if mode == "pilot" else [(mode, pair)])
matrix = [{"leg": leg, "index": i, "count": count, "event": event, "pair": pair, "label": pair.replace("/", "-") if leg == "pair" else leg, "storage": storage,
           "workers": workers, "resume": " ".join(map(str, resume))}
          for leg, pair in legs for i in indices]
with open(os.environ["GITHUB_OUTPUT"], "a") as output:
    print("matrix=" + json.dumps({"include": matrix}, separators=(",", ":")), file=output)
print(f"{event}: {mode}, shards {indices}/{count}, {workers} workers per runner")
