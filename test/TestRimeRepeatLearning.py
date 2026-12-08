"""Trace the compiled librime with synthetic pinyin and isolated test userdbs."""
import argparse
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile

SCHEMA = """
schema:
  schema_id: repeat_lab
  name: Repeat Lab
  version: "1"
engine:
  processors: [speller, selector, navigator, express_editor]
  segmentors: [abc_segmentor, fallback_segmentor]
  translators: [script_translator]
speller:
  alphabet: abcdefghijklmnopqrstuvwxyz
  delimiter: " '"
translator:
  dictionary: repeat_lab
$option  enable_sentence: false
menu:
  page_size: 5
"""
DICT = """---
name: repeat_lab
version: "1"
sort: by_weight
...
做\tzuo\t3200000
作\tzuo\t2430000
坐\tzuo\t1106000
左\tzuo\t538000
←\tzuo\t320000
四个汉字\tsi ge han zi\t500
八个汉字放在一起\tba ge han zi fang zai yi qi\t500
"""


def checked_run(command, cwd):
    result = subprocess.run(
        command, cwd=cwd, capture_output=True, encoding="utf-8", errors="replace", timeout=60
    )
    if result.returncode:
        raise RuntimeError(
            f"{command[0]} returned {result.returncode}\n{result.stdout}\n{result.stderr}"
        )
    return result.stdout


def run(trace_path, manager_path, trace, option):
    with tempfile.TemporaryDirectory(prefix="rime-repeat-") as tmp:
        root = Path(tmp)
        (root / "default.yaml").write_text(
            "config_version: '1'\nschema_list:\n  - schema: repeat_lab\n", encoding="utf-8"
        )
        opt = "" if option is None else f"  repeat_learning: {str(option).lower()}\n"
        (root / "repeat_lab.schema.yaml").write_text(
            SCHEMA.replace("$option", opt), encoding="utf-8"
        )
        (root / "repeat_lab.dict.yaml").write_text(DICT, encoding="utf-8")
        output = checked_run([trace_path, ".", trace], cwd=root)
        checked_run([manager_path, "-b", "repeat_lab"], cwd=root)
        snap = next(root.rglob("repeat_lab.userdb.txt")).read_text(encoding="utf-8-sig")
        arrow_line = next(line for line in snap.splitlines() if "\t←\t" in line)
        return {
            "c": int(re.search(r"\bc=(\d+)", arrow_line)[1]),
            "d": float(re.search(r"\bd=([\d.eE+-]+)", arrow_line)[1]),
            "rank": [line.split("\t")[1] for line in output.splitlines() if "\t" in line],
        }


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--trace", type=Path, required=True)
    args.add_argument("--manager", type=Path, required=True)
    args = args.parse_args()

    results = {}
    for case in ("burst", "gap4", "gap8", "mixed", "cancel", "rank", "cold", "undo"):
        baseline, trial = [run(args.trace, args.manager, case, opt) for opt in (False, True)]
        assert baseline["c"] == trial["c"], (case, baseline, trial)
        results[case] = baseline, trial
        print(case, json.dumps((baseline, trial)), flush=True)

    base, trial = results["burst"]
    assert run(args.trace, args.manager, "burst", None) == base
    assert base["c"] == 10 and trial["d"] < 0.6 * base["d"]
    assert results["cancel"] == results["burst"]
    assert results["burst"][1]["d"] < results["mixed"][1]["d"] < results["mixed"][0]["d"]
    for case in ("gap4", "gap8"):
        base, trial = results[case]
        assert math.isclose(base["d"], trial["d"]), (case, base, trial)
    base, trial = results["rank"]
    assert base["rank"].index("←") < trial["rank"].index("←")
    base, trial = results["cold"]
    assert base["rank"][0] == trial["rank"][0] == "←"
    assert results["undo"] == ({"c": 1, "d": 1.0, "rank": []},) * 2


if __name__ == "__main__":
    main()
