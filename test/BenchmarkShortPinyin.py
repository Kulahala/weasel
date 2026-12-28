"""Replay deterministic short-pinyin cases through TestWeaselEnhancedEngine.exe."""
import argparse
from collections import defaultdict
import hashlib
import json
import math
from pathlib import Path
import random
import re
import subprocess
import tempfile

from rime_fixture import apply_emoji_profile, stage_engine


WORDS = """
nihao 你好 xiexie 谢谢 zaijian 再见 shijie 世界 xuexi 学习 zhongguo 中国 dianhua 电话 gongzuo 工作
shijian 时间 pengyou 朋友 xihuan 喜欢 zhongwen 中文 shuru 输入 fangfa 方法 jintian 今天 mingtian 明天
wanshang 晚上 chifan 吃饭 chezhan 车站 yinyue 音乐 gaoxing 高兴 zhaopian 照片 guanggao 广告 dongxi 东西
ruhe 如何 jianpan 键盘 wenti 问题 xiaoxi 消息 ruanjian 软件 gengxin 更新 gaosu 告诉 xiugai 修改
diannao 电脑 shouji 手机 shuoming 说明 youxi 游戏 lianxi 联系 wenjian 文件 zhanghao 账号 yihou 以后
haochi 好吃 shanghai 上海 yonghu 用户 beijing 北京 weixin 微信 meiyou 没有 shenme 什么 xianzai 现在
kuaile 快乐 yingyu 英语 gongsi 公司 bangzhu 帮助 dizhi 地址 anquan 安全 kaihui 开会 xiawu 下午
xiexieni 谢谢你 bukeqi 不客气 weishenme 为什么 shurufa 输入法 meiguanxi 没关系 zenmeban 怎么办 duibuqi 对不起 nihaoma 你好吗
""".split()
ENGLISH = """
python javascript apple google windows error github visual studio unreal engine server client input
output keyboard string include return false true class int float function lambda public static vector
switch start steam render build test file delete space game chat update git code main config login vscode
node debug repeat system binary hello world android java mysql docker http https array async reset void
for while case break const cpp rust shell gpt data gif cache order select install browser helloexcel
print json swift power memory linux
""".split()
MIXED = """
nh nhhao nih nhao nhma nhm zg zhongg zguo zhonggu zhongw zwen shurf srfa dianh gongz shij zjs xxi
xuex xiex mingt mingting xiaw wansh pengy nihaoshj zhongguoren woaini woaizg xi'an fan'an chang'an
xian shangge changge lenggong pingan jianan tiaowu yinyue mengxiang zhangsan zhanghao sheji zheli
lianjie fangan yingxiong keyi tongyi shuoming gongyuan weiwu diyici shiyong
""".split()
LONG = """
nihaoshijie 你好世界 wanshangyiqichifanba 晚上一起吃饭吧 wansahangyiqichifanba 晚上一起吃饭吧
nhiaoshijie 你好世界 wozaishiyongshurufa 我在使用输入法 jintiantianqihenhao 今天天气很好
""".split()
REPEAT = "niihao 你好 nnihao 你好 nihhao 你好 zaiijian 再见 shijjie 世界 xuexii 学习 dianhhua 电话".split()
# QWERTY positions in quarter-key units, accounting for staggered rows.
KEYS = {
    c: (4 * i + offset, y)
    for y, (offset, row) in enumerate([(0, "qwertyuiop"), (1, "asdfghjkl"), (3, "zxcvbnm")])
    for i, c in enumerate(row)
}


def neighbors(letter):
    x, y = KEYS[letter]
    for other, (xx, yy) in KEYS.items():
        if (y == yy and abs(x - xx) == 4) or (abs(y - yy) == 1 and abs(x - xx) <= 3):
            yield other


def errors(code):
    for i, letter in enumerate(code):
        if i + 1 < len(code) and code[i + 1] != letter:
            yield "swap", code[:i] + code[i:i + 2][::-1] + code[i + 2:]
        if len(code) > 4:
            yield "missing", code[:i] + code[i + 1:]
        for other in neighbors(letter):
            yield "neighbor", code[:i] + other + code[i + 1:]


def fixed_cases():
    for code, target in zip(WORDS[::2], WORDS[1::2]):
        yield "normal", code, code, target
        # Collapse identical edits of the same word. Keep ambiguous and legal spellings.
        for group, raw in dict.fromkeys(errors(code)):
            yield group, raw, code, target
    for group, pairs in (("repeat", REPEAT), ("long", LONG)):
        for raw, target in zip(pairs[::2], pairs[1::2]):
            yield group, raw, raw, target
    for group, codes in (("english", ENGLISH), ("mixed", MIXED)):
        for raw in codes:
            yield group, raw, raw, None


def entries(path):
    with path.open(encoding="utf-8-sig") as stream:
        for line in stream:
            if not line.startswith("#") and "\t" in line:
                yield line.rstrip("\r\n").split("\t")


def public_words(data):
    words = []
    exclude = set(WORDS[::2])
    for fields in entries(data / "cn_dicts/base.dict.yaml"):
        if len(fields) != 3 or not fields[2].isdigit():
            continue
        text, spelling, frequency = fields
        if not re.fullmatch(r"[一-龥]{2,3}", text) or not re.fullmatch(r"[a-z]+( [a-z]+){1,2}", spelling):
            continue
        code = spelling.replace(" ", "")
        if 4 <= len(code) <= 9 and code not in exclude:
            words.append((int(frequency), spelling, text))
    by_code = {}
    for _, spelling, text in sorted(words, reverse=True):
        by_code.setdefault(spelling.replace(" ", ""), (text, spelling.split()))
    return by_code


def extended_cases(data):
    rng = random.Random(91228)
    by_code = public_words(data)
    for code in rng.sample(list(by_code)[:4500], 1000):
        target, parts = by_code[code]
        yield "normal", code, code, target
        for i in range(len(parts)):
            raw = "".join(s[0] if i == j else s for j, s in enumerate(parts))
            if raw != code and len(raw) >= 4:
                yield "mixed", raw, code, target
        variants = defaultdict(list)
        for group, raw in errors(code):
            variants[group].append(raw)
        for group in ("swap", "missing", "neighbor"):
            if variants[group]:
                yield group, rng.choice(variants[group]), code, target
        i = rng.randrange(len(code))
        if len(code) < 9:
            yield "repeat", code[:i] + code[i] + code[i:], code, target
    english = {fields[1] for path in (data / "en_dicts").glob("*.dict.yaml")
               for fields in entries(path) if re.fullmatch("[a-z]{4,9}", fields[1])}
    prefixes = {word[:-1] for word in english if len(word) >= 5} - english
    for group, codes, count in (("english", english, 2000), ("prefix", prefixes, 650)):
        for code in rng.sample(sorted(codes), count):
            yield group, code, code, None


def typing_cases(data):
    """Replay a balanced error sample. Frequencies here do not estimate a user's error rate."""
    rng = random.Random(381947)
    by_code = public_words(data)
    for code in rng.sample(list(by_code)[:20000], 500):
        target, parts = by_code[code]
        yield "normal", code, code, target
        boundaries = {len("".join(parts[:i])) for i in range(1, len(parts))}
        variants = defaultdict(list)
        for group, raw in errors(code):
            if group == "swap":
                cut = next(i + 1 for i in range(len(code)) if code[i] != raw[i])
                group = "across" if cut in boundaries else "inside"
            variants[group].append(raw)
        for group, options in variants.items():
            yield group, rng.choice(options), code, target
        i = rng.randrange(len(code))
        yield "repeat", code[:i] + code[i] + code[i:], code, target
        # Type one extra letter on either side of the intended key. Do not
        # conflate a neighboring key slip with a second copy of either neighbor.
        for group in ("extra_near", "extra_far"):
            i = rng.randrange(len(code))
            at = i + rng.randrange(2)
            adjacent = code[max(0, at - 1):at + 1]
            if group == "extra_near":
                letters = set(neighbors(code[i]))
            else:
                letters = set(KEYS) - {c for a in adjacent for c in neighbors(a)}
            choices = sorted(letters - set(adjacent))
            yield group, code[:at] + rng.choice(choices) + code[at:], code, target
        short = rng.choice([i for i, part in enumerate(parts) if len(part) > 1])
        raw = "".join(s[0] if j == short else s for j, s in enumerate(parts))
        yield "mixed", raw, code, target

    # Keep the same input twice when the intended word differs. Restoring
    # the missing or reversed letters must not displace the literal meaning.
    for raw, code, target in (
        ("xina", "xina", "吸纳"), ("xina", "xian", "西安"), ("xian", "xian", "西安"),
        ("xi'an", "xi'an", "西安"), ("shizi", "shizi", "柿子"), ("shizi", "shizhi", "食指"),
        ("shizhi", "shizhi", "食指"), ("shangge", "shangge", "上个"),
        ("qiyexinarencai", "qiyexinarencai", "企业吸纳人才"),
        ("liechexiayizhanxina", "liechexiayizhanxian", "列车下一站西安"),
        ("shiziteng", "shizhiteng", "食指疼"), ("mailejigeshizi", "mailejigeshizi", "买了几个柿子"),
        ("niihao", "nihao", "你好"), ("shenem", "shenme", "什么"),
    ):
        yield "literal" if raw == code else "intent", raw, code, target
    for raw, code, target in (
        ("woyaohibeikafeoi", "woyaoyibeikafei", "我要一杯咖啡"),
        ("ruugoyouwenntijiugaosuwo", "ruguoyouwentijiugaosuwo", "如果有问题就告诉我"),
        ("wozaushiyongshurudfa", "wozaishiyongshurufa", "我在使用输入法"),
        ("qwozaidiieshang", "wozaiditieshang", "我在地铁上"),
        ("maiilejigeshijzi", "mailejigeshizi", "买了几个柿子"),
        ("woxianngquxianlpvyou", "woxiangquxianlvyou", "我想去西安旅游"),
    ):
        yield "sentence", code, code, target
        yield "long_multi", raw, code, target
    for fields in entries(data / "en_dicts/cn_en.txt"):
        if len(fields) >= 2 and re.fullmatch("[a-z]+", fields[1]):
            yield "cn_en", fields[1], fields[1], fields[0]
    for raw in ENGLISH:
        yield "english", raw, raw, None
    for raw in ("imgui sizeu isize uxing yaxis ulong getcontext nullptr consteval mutex "
                "cinfo getmodulefilename getmodulefilenamea").split():
        yield "code", raw, raw, None


def parse(output, cases):
    # Some keystrokes correspond to multiple intended words. Never key results by raw code.
    lines = iter(output.splitlines())

    def read(tag):
        fields = next(lines, "").split("\t")
        if fields[0] != tag:
            raise ValueError(f"Expected {tag}, got {fields!r}")
        return fields[1:]

    rows = []
    for group, raw, code, target in cases:
        times = []
        for i in range(len(raw)):
            elapsed, handled = read("KEY")
            if handled != "1":
                raise ValueError(f"Unhandled key {i + 1} of {raw}")
            times.append(float(elapsed))
        final_code, *menu = read("FINAL")
        full_code, *full = read("FULL")
        commit, = read("RAW")
        if final_code != raw or full_code != raw or commit != raw:
            raise ValueError(f"Input or Enter mismatch for {raw}: {final_code}, {full_code}, {commit}")
        # Blank FULL slots are partial candidates. Keep their positions in the page.
        rows.append(dict(group=group, raw=raw, code=code, target=target,
                         menu=menu[:5], full=full[:5], keys_ms=times))
    if next(lines, None) is not None:
        raise ValueError("Unexpected extra probe output")
    return rows


def summarize(rows, baseline=None):
    groups = defaultdict(list)
    for i, row in enumerate(rows):
        groups[row["group"]].append(i)
        if row["group"] == "missing" and row["raw"] == row["code"][1:]:
            groups["missing_initial"].append(i)
    groups["all"] = list(range(len(rows)))
    result = {}
    for group, indices in groups.items():
        times = sorted(ms for i in indices for ms in rows[i]["keys_ms"])
        summary = dict(count=len(indices), keys=len(times),
                       p50_ms=times[math.ceil(len(times) * .50) - 1],
                       p95_ms=times[math.ceil(len(times) * .95) - 1])
        targets = [i for i in indices if rows[i]["target"] is not None]
        if targets:
            summary["targets"] = len(targets)
            for k in (1, 5):
                summary[f"top{k}"] = sum(rows[i]["target"] in rows[i]["full"][:k] for i in targets)
                if baseline:
                    summary[f"lost{k}"] = sum(
                        rows[i]["target"] in baseline[i]["full"][:k] and
                        rows[i]["target"] not in rows[i]["full"][:k] for i in targets
                    )
        if baseline:
            for k in (1, 5):
                summary[f"changed{k}"] = sum(
                    any(rows[i][field][:k] != baseline[i][field][:k] for field in ("menu", "full"))
                    for i in indices
                )
        result[group] = summary
    return result


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--probe", type=Path, required=True)
    cli.add_argument("--data", type=Path, required=True)
    cli.add_argument("--enhanced", type=Path, required=True)
    mode = cli.add_mutually_exclusive_group()
    mode.add_argument("--extended", action="store_true", help="sample the bundled public dictionaries")
    mode.add_argument("--typing", action="store_true", help="sample typing errors and ambiguous intentions")
    cli.add_argument("--baseline", type=Path, help="earlier JSON report with the same ordered cases")
    cli.add_argument("--output", type=Path, required=True)
    args = cli.parse_args()
    if args.typing:
        cases = list(typing_cases(args.data))
    else:
        cases = list(extended_cases(args.data) if args.extended else fixed_cases())
    baseline = None
    if args.baseline:
        if args.output.resolve() == args.baseline.resolve():
            cli.error("Keep the baseline and the new report in separate files")
        baseline = json.loads(args.baseline.read_text(encoding="utf-8"))["rows"]
        if [(r["group"], r["raw"], r["code"], r["target"]) for r in baseline] != cases:
            cli.error("Baseline cases or order differ")
    with tempfile.TemporaryDirectory(prefix="weasel-benchmark-") as folder:
        root = Path(folder)
        probe, data, profile = stage_engine(root, args)
        engine = hashlib.sha256((root / "rime.dll").read_bytes()).hexdigest()
        marker = (data / "ime-ort-model/engine.sha256").read_text(encoding="ascii")
        if engine != marker.strip().lower():
            raise ValueError("The staged DLL does not match the model's engine.sha256")
        apply_emoji_profile(root)
        if b"emoji_dynamic" not in (profile / "rime_ice.custom.yaml").read_bytes():
            raise RuntimeError("Expected the packaged dynamic Emoji profile")
        raw = "".join(case[1] + "\n" for case in cases)
        run = subprocess.run([probe, data, profile], cwd=root, input=raw.encode("ascii"),
                             capture_output=True, timeout=600)
        if run.returncode:
            raise RuntimeError(f"Probe failed {run.returncode}: {run.stderr[-3000:]!r}")
        rows = parse(run.stdout.decode("utf-8"), cases)
    summary = summarize(rows, baseline)
    for group, values in summary.items():
        print(group, values)
    report = dict(engine_sha256=engine, summary=summary, rows=rows)
    args.output.write_text(json.dumps(report, ensure_ascii=False) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
