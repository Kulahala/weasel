"""Validate installer profile migration and Emoji learning with a synthetic user."""
import argparse
import subprocess
import tempfile
from pathlib import Path

from rime_fixture import apply_emoji_profile, stage_engine

parser = argparse.ArgumentParser()
parser.add_argument("--probe", type=Path, required=True)
parser.add_argument("--data", type=Path, required=True)
parser.add_argument("--enhanced", type=Path, required=True)
args = parser.parse_args()

with tempfile.TemporaryDirectory(prefix="weasel-emoji-fixture-") as folder:
    root = Path(folder)
    probe, data, profile = stage_engine(root, args)
    sentinel = profile / "synthetic-private-sentinel.txt"
    sentinel.write_text("private test fixture", encoding="ascii")
    apply_emoji_profile(root)
    config = profile / "rime_ice.custom.yaml"
    first = config.read_bytes()
    apply_emoji_profile(root)
    assert config.read_bytes() == first, "migration is not idempotent"
    assert b"enable_long_correction" in first and b"emoji_dynamic" in first
    assert sentinel.read_text(encoding="ascii") == "private test fixture"
    target = "🙆‍♂️"

    def query(lines):
        result = subprocess.run(
            [probe, data, profile],
            input=("\n".join(lines) + "\n").encode("utf-8"),
            capture_output=True, timeout=180, check=True, cwd=root)
        return [line.split("\t") for line in result.stdout.decode("utf-8").splitlines()]

    start = query(["wansahangyiqichifanba", "tongyi"])
    assert start[0][1] == "晚上一起吃饭吧", start[0]
    cold = start[1][1:]
    assert cold[0] == "同意" and 3 <= cold.index(target) < 10, cold
    trained = query(["tongyi\t" + target] * 12 + ["tongyi"])
    assert sum(row == ["COMMIT", target] for row in trained) == 12, trained
    rank = trained[-1][1:].index(target)
    assert rank < cold.index(target), (rank, cold)
    after = query(["tongyi", "off", "tongyi"])
    assert after[0][1:].index(target) <= rank + 1, after[0]
    assert target not in after[1], after[1]
    # The extra word must leave the original fifth choice reachable with PageDown + 1.
    edits = (("nihap", "你好", 1), ("jntian", "今天", 1), ("xueix", "学习", 1),
             ("nhiao", "你好", 2), ("zunshoi", "遵守", 1), ("iexie", "谢谢", 2),
             ("hijian", "时间", 3), ("ianyi", "编译", 6),
             ("kanahi", "看海", 3), ("tonkgu", "痛苦", 3))
    selected = query([raw + "\t" + word for raw, word, _ in edits])
    assert len(selected) == len(edits) * 2, selected
    for i, (raw, word, rank) in enumerate(edits):
        menu, commit = selected[2 * i:2 * i + 2]
        assert menu[rank] == word and commit == ["COMMIT", word], (raw, menu, commit)
        if raw == "iexie":
            assert menu[1:4] == ["刻写", "谢谢", "可写"], menu
        # Omit a redundant full correction but keep a separate partial match.
        if raw == "kanahi":
            assert menu[1:6].count(word) == 1, menu
        if raw == "tonkgu":
            assert menu[3:5] == [word, word], menu
    # Replay BackSpace through process_key, including a fully erased composition.
    # The digits and Space must consume the same spelling as typing it directly.
    retype = (
        ("xina\b\ban", "xian", "西安", 4),
        ("xian\b\bna", "xina", "吸纳", 1),
        ("shizi\bhi", "shizhi", "食指", 5),
        ("shizhi\b\bi", "shizi", "柿子", 3),
        ("shenme\b\bem", "shenem", "什么", 2),
        ("shenem" + "\b" * 6 + "yqaoqiu", "yqaoqiu", "要求", 2),
        ("woyaohibeikafeoi", "woyaohibeikafeoi", "我要一杯咖啡", 1),
    )
    replay = query([keys + "\t" + word for keys, _, word, _ in retype])
    assert len(replay) == 2 * len(retype), replay
    for i, (_, spelling, word, position) in enumerate(retype):
        menu, commit = replay[2 * i:2 * i + 2]
        assert menu[0] == spelling and menu[position] == word, (spelling, menu)
        assert commit == ["COMMIT", word], (spelling, commit)
    # A learned correction may move another whole word onto page two.
    # It must remain selectable there, even across a restart.
    before, menu, commit = query(["hihou", "uihou\t以候"])
    assert before[6] == "一吼" and menu[6] == "以候", (before, menu)
    assert commit == ["COMMIT", "以候"], commit
    menu, commit = query(["hihou\t一吼"])
    assert menu[1:3] == ["以后", "以候"] and "一吼" in menu[6:11], (menu, commit)
    assert commit == ["COMMIT", "一吼"], (menu, commit)
    # A learned mixed spelling must outrank a plausible typo after restart.
    learned = query(["nihuianpai\t你会安排", "jiunatian\t就那天"] * 3)
    assert learned[1::2] == [["COMMIT", "你会安排"], ["COMMIT", "就那天"]] * 3, learned
    mixed = query(["nihap", "jntian"])
    assert [menu[1] for menu in mixed] == ["你会安排", "就那天"], mixed
    print("Emoji migration, reserve, learning, restart, off option, commits, retyping and user priority passed.")
