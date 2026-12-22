"""Validate installer profile migration and Emoji learning with a synthetic user."""
import argparse
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("--probe", type=Path, required=True)
parser.add_argument("--data", type=Path, required=True)
parser.add_argument("--enhanced", type=Path, required=True)
args = parser.parse_args()

with tempfile.TemporaryDirectory(prefix="weasel-emoji-fixture-") as folder:
    root = Path(folder)
    profile = root / "profile"
    profile.mkdir()
    sentinel = profile / "synthetic-private-sentinel.txt"
    sentinel.write_text("private test fixture", encoding="ascii")
    data = root / "data"
    shutil.copytree(args.data, data)
    shutil.copy2(args.enhanced / "rime_ice.schema.yaml", data)
    shutil.copytree(args.enhanced / "ime-ort-model", data / "ime-ort-model")
    shutil.copytree(args.enhanced / "ime-ort-runtime", root / "ime-ort-runtime")
    shutil.copy2(args.enhanced / "rime.dll", root)
    shutil.copy2(args.probe, root / "emoji-probe.exe")
    env = dict(os.environ)
    env.pop("PSMODULEPATH", None)
    env["LOCALAPPDATA"] = str(root / "local")
    command = ["powershell.exe", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
               "-File", str(data / "emoji-update/Apply.ps1"), "-Profile", str(profile),
               "-InstallRoot", str(root)]
    subprocess.run(command, env=env, check=True)
    config = profile / "rime_ice.custom.yaml"
    first = config.read_bytes()
    subprocess.run(command, env=env, check=True)
    assert config.read_bytes() == first, "migration is not idempotent"
    assert b"enable_long_correction" in first and b"emoji_dynamic" in first
    assert sentinel.read_text(encoding="ascii") == "private test fixture"
    target = "🙆‍♂️"

    def query(lines):
        result = subprocess.run(
            [str(root / "emoji-probe.exe"), str(data), str(profile)],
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
    print("Emoji profile migration, first-page reserve, learning, restart, off option, and correction verified.")
