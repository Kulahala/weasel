"""Stage the packaged AMD64 engine and an isolated profile for native probes."""
import os
from pathlib import Path
import shutil
import subprocess


def stage_engine(root: Path, args):
    data = root / "data"
    profile = root / "profile"
    profile.mkdir()
    shutil.copytree(args.data, data)
    shutil.copy2(args.enhanced / "rime_ice.schema.yaml", data)
    shutil.copytree(args.enhanced / "ime-ort-model", data / "ime-ort-model")
    shutil.copytree(args.enhanced / "ime-ort-runtime", root / "ime-ort-runtime")
    shutil.copy2(args.enhanced / "rime.dll", root)
    probe = root / "ime-probe.exe"
    shutil.copy2(args.probe, probe)
    return probe, data, profile


def apply_emoji_profile(root: Path) -> None:
    env = dict(os.environ)
    env.pop("PSMODULEPATH", None)
    env["LOCALAPPDATA"] = str(root / "local")
    env["APPDATA"] = str(root / "roaming")
    command = ["powershell.exe", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
               "-File", str(root / "data/emoji-update/Apply.ps1"), "-Profile", str(root / "profile"),
               "-InstallRoot", str(root)]
    subprocess.run(command, env=env, check=True, cwd=root, timeout=60)
