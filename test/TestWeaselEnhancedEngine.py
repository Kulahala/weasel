"""Run the release-staged AMD64 core in a scratch Rime data/user tree."""
import argparse
import subprocess
import tempfile
from pathlib import Path

from rime_fixture import stage_engine


# None of these identifiers has a full Chinese match in the original profile.
IDENTIFIERS = (
    "getmodulefilename", "getmodulefilenamea", "getenhmetafile", "setenhmetafile",
    "nfilenamelength", "ustepifanicur", "bautolongpath", "bopenfiledialog", "bhide",
)


CASES = (
    ("nihaoshijie", "你好世界"),
    ("wanshangyiqichifanba", "晚上一起吃饭吧"),
    ("wansahangyiqichifanba", "晚上一起吃饭吧"),
    ("nhiaoshijie", "你好世界"),
    ("javascript", None),
    ("xian", None),
    ("niihao", "\u4f60\u597d"),
    ("nnihao", "\u4f60\u597d"),
    ("nihhao", "\u4f60\u597d"),
    ("zaiijian", "\u518d\u89c1"),
    ("shijjie", "\u4e16\u754c"),
    ("xuexii", "\u5b66\u4e60"),
    ("dianhhua", "\u7535\u8bdd"),
    ("nihao", "\u4f60\u597d"),
    ("xiexie", "\u8c22\u8c22"),
    ("zhongguo", "\u4e2d\u56fd"),
    ("shangge", "\u4e0a\u4e2a"),
    ("changge", "\u5531\u6b4c"),
    ("lenggong", "\u51b7\u5bab"),
    ("python", "python"),
    ("apple", "apple"),
    ("google", "Google"),
    ("nihaao", None),
    ("eerrror", None),
    ("nihap", "你好"),
    ("zunshoi", "遵守"),  # Previously visible as the first item but left a suffix.
    ("niaho", "你好"),
    ("xueix", "学习"),
    ("jntian", "今天"),
    ("zhogguo", "中国"),
    ("nhiao", "你好"),
    ("nhao", "您好"),
    ("srfa", "输入法"),
    ("njhao", "那就好"),
    ("niho", "霓虹"),
    ("zhonggu", "中古"),
    ("xi'an", "西安"),
    ("xvexi", "学习"),
    ("jvtudi", None),
    ("jutudi", None),
    ("file", "file"),
    ("node", "node"),
    ("while", "while"),
    ("yaxis", None),
    ("iexie", "刻写"),
    ("hijian", "意见"),
    ("iaoxi", "辽西"),
    ("hihao", "你好"),
    ("uxing", "U形"),
    ("ulong", None),
    ("isize", None),
    ("xina", "吸纳"),
    ("shizi", "狮子"),
    ("shizhi", "是指"),
    ("qiyexinarencai", "企业吸纳人才"),
    ("shenme", "什么"),
    ("shenem", "深二模"),
    ("yqaoqiu", "一起熬求"),
    ("tonkgu", "同控股"),
    ("yicahn", "一刹那"),
    ("sizeu", None),
    ("swhuying", "首尾呼应"),
    ("yaoay", "摇啊摇"),
    ("goyuyan", "Go语言"),
    ("pnjie", "PN结"),
    ("itye", "IT业"),
    ("djwuqu", "DJ舞曲"),
    ("gpuhao", "G谱号"),
    ("upzhu", "Up主"),
    *((code, None) for code in IDENTIFIERS),
    ("woyaohibeikafeoi", "我要一杯咖啡"),
    ("ruugoyouwenntijiugaosuwo", "如果有问题就告诉我"),
    ("wozaushiyongshurudfa", "我在使用输入法"),
)


def main() -> None:
    p = argparse.ArgumentParser()
    p.add_argument("--probe", type=Path, required=True)
    p.add_argument("--data", type=Path, required=True)
    p.add_argument("--enhanced", type=Path, required=True)
    args = p.parse_args()
    with tempfile.TemporaryDirectory(prefix="weasel-release-engine-") as directory:
        work = Path(directory)
        probe, data, user = stage_engine(work, args)
        raw = "\n".join(x[0] for x in CASES) + "\n"
        trial = subprocess.run([probe, data, user],
                               input=raw.encode("ascii"), capture_output=True, timeout=120, cwd=work)
        if trial.returncode:
            raise RuntimeError(f"Rime release smoke failed {trial.returncode}: {trial.stderr[-3000:]!r}")
        result = trial.stdout.decode("utf-8")
        candidates = {}
        full_candidates = {}
        commits = []
        for line in result.splitlines():
            fields = line.split("\t")
            if fields[0] == "FINAL":
                candidates[fields[1]] = fields[2:]
            elif fields[0] == "FULL":
                full_candidates[fields[1]] = fields[2:]
            elif fields[0] == "RAW":
                commits.append(fields[1])
        assert commits == [x[0] for x in CASES], commits
        for code, expected in CASES[:3]:
            assert full_candidates[code][0] == expected, (code, full_candidates[code])
        assert "你好世界" in full_candidates["nhiaoshijie"][:5], full_candidates["nhiaoshijie"]
        # The alternate spelling of ju must not turn jv into a neighboring nv.
        assert full_candidates["jvtudi"][0] == full_candidates["jutudi"][0] != ""
        # The legal interpretation is deliberately retained as one option in the page.
        assert "玩啥昂一起吃饭吧" in candidates["wansahangyiqichifanba"], candidates["wansahangyiqichifanba"]
        # Stock OpenCC may append an emoji to a word in this unmigrated profile.
        # The higher-weight original runner-up of hijian must keep its place.
        assert full_candidates["iexie"][:2] == ["刻写", "谢谢"], full_candidates["iexie"]
        assert full_candidates["hijian"][:3] == ["意见", "一件", "时间"], full_candidates["hijian"]
        assert full_candidates["iaoxi"][:2] == ["辽西", "消息"], full_candidates["iaoxi"]
        assert "只好" in full_candidates["hihao"][1:5], full_candidates["hihao"]
        for code in ("ulong", "isize"):
            assert not candidates[code], (code, candidates[code])
        # Literal spelling takes precedence even when another intent is plausible.
        assert full_candidates["xian"][0] == "先" and "西安" in full_candidates["xian"][:5]
        assert "西安" not in full_candidates["xina"]
        assert "柿子" in full_candidates["shizi"] and "食指" not in full_candidates["shizi"]
        assert "食指" in full_candidates["shizhi"]
        # Recovery follows the original full choices, ahead of partial matches.
        for code, position, word in (("shenem", 2, "什么"), ("yqaoqiu", 2, "要求"),
                                     ("tonkgu", 3, "痛苦"), ("yicahn", 2, "遗产")):
            assert full_candidates[code][position - 1] == word, (code, full_candidates[code])
        for code in IDENTIFIERS:
            assert not any(full_candidates[code]), (code, full_candidates[code])
        assert "四组" not in candidates["sizeu"][:5]
        assert "输赢" not in candidates["swhuying"][:5]
        for code, expected in CASES[6:]:
            if expected is None:
                continue
            full = full_candidates[code]
            if code == "nhiao":
                assert full[:2] == ["女孩哦", expected], (code, full)
            elif code == "dianhhua":
                assert expected in full[:5], (code, full)
            else:
                assert full and full[0] == expected, (code, full)
        print(f"AMD64 staged release passed {len(CASES)} compositions covering "
              "short and long corrections, mixed spelling, English and raw Enter.")


if __name__ == "__main__":
    main()
