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
  enable_sentence: false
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


def run(trace_path, manager_path, trace, legacy_setting=False):
    with tempfile.TemporaryDirectory(prefix="rime-repeat-") as tmp:
        root = Path(tmp)
        (root / "default.yaml").write_text(
            "config_version: '1'\nschema_list:\n  - schema: repeat_lab\n", encoding="utf-8"
        )
        schema = (
            SCHEMA.replace("  enable_sentence:", "  repeat_learning: false\n  enable_sentence:")
            if legacy_setting else SCHEMA
        )
        (root / "repeat_lab.schema.yaml").write_text(schema, encoding="utf-8")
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
        results[case] = result = run(args.trace, args.manager, case)
        print(case, json.dumps(result), flush=True)

    burst = results["burst"]
    assert burst["c"] == 10 and math.isclose(burst["d"], 5.06244, abs_tol=1e-5)
    assert results["cancel"] == burst
    assert run(args.trace, args.manager, "burst", legacy_setting=True) == burst
    assert burst["d"] < results["mixed"]["d"] < results["gap4"]["d"]
    for case in ("gap4", "gap8"):
        assert results[case]["c"] == 10
        assert math.isclose(results[case]["d"], 9.56392, abs_tol=1e-5), results[case]
    assert results["rank"]["rank"].index("←") == 11
    assert results["cold"]["rank"][0] == "←"
    assert results["undo"] == {"c": 1, "d": 1.0, "rank": []}


if __name__ == "__main__":
    main()
