"""Run the release-staged AMD64 core in a scratch Rime data/user tree."""
import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path


CASES = (
    ("nihaoshijie", "你好世界"),
    ("wanshangyiqichifanba", "晚上一起吃饭吧"),
    ("wansahangyiqichifanba", "晚上一起吃饭吧"),
    ("nhiaoshijie", "你好世界"),
    ("javascript", None),
    ("xian", None),
)


def main() -> None:
    p = argparse.ArgumentParser()
    p.add_argument("--probe", type=Path, required=True)
    p.add_argument("--data", type=Path, required=True)
    p.add_argument("--enhanced", type=Path, required=True)
    args = p.parse_args()
    with tempfile.TemporaryDirectory(prefix="weasel-release-engine-") as directory:
        work = Path(directory)
        data = work / "data"
        user = work / "user"
        user.mkdir()
        shutil.copytree(args.data, data)
        shutil.copy2(args.enhanced / "rime_ice.schema.yaml", data)
        shutil.copytree(args.enhanced / "ime-ort-model", data / "ime-ort-model")
        shutil.copytree(args.enhanced / "ime-ort-runtime", work / "ime-ort-runtime")
        shutil.copy2(args.enhanced / "rime.dll", work)
        shutil.copy2(args.probe, work / "ime-probe.exe")
        raw = "\n".join(x[0] for x in CASES) + "\n"
        trial = subprocess.run([str(work / "ime-probe.exe"), str(data), str(user)],
                               input=raw.encode("ascii"), capture_output=True, timeout=120, cwd=work)
        if trial.returncode:
            raise RuntimeError(f"Rime release smoke failed {trial.returncode}: {trial.stderr[-3000:]!r}")
        result = trial.stdout.decode("utf-8")
        candidates = {}
        commits = []
        for line in result.splitlines():
            fields = line.split("\t")
            if fields[0] == "FINAL":
                candidates[fields[1]] = fields[2:]
            elif fields[0] == "RAW":
                commits.append(fields[1])
        assert commits == [x[0] for x in CASES], commits
        for code, expected in CASES[:3]:
            assert candidates[code][0] == expected, (code, candidates[code])
        # 'nhiao' uses the existing Lua path; allow it to be below the first candidate.
        assert "你好世界" in candidates["nhiaoshijie"][:5], candidates["nhiaoshijie"]
        # The legal interpretation is deliberately retained as one option in the page.
        assert "玩啥昂一起吃饭吧" in candidates["wansahangyiqichifanba"], candidates["wansahangyiqichifanba"]
        print(f"AMD64 staged release: {len(CASES)} compositions; raw Enter unchanged; both legal interpretations selectable.")


if __name__ == "__main__":
    main()
