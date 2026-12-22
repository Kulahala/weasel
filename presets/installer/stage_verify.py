"""Generate the installer verification manifest from the actual compiled payload."""
from pathlib import Path
import hashlib
import json
import shutil

root = Path(__file__).resolve().parents[2]
out = root / "output"
enh = out / "ime-enhanced"
common = {
    "WeaselSetup.exe": "WeaselSetup.exe",
    "weasel.dll": "weasel.dll",
    "data/rime_ice.schema.yaml": "data/rime_ice.schema.yaml",
    "data/emoji-update/Apply.ps1": "data/emoji-update/Apply.ps1",
}
amd64 = {**common, "WeaselServer.exe": "WeaselServer.exe",
         "WeaselDeployer.exe": "WeaselDeployer.exe",
         "weaselx64.dll": "weaselx64.dll", "rime.dll": "rime.dll",
         "WinSparkle.dll": "WinSparkle.dll"}
x86 = {**common, **{name: "Win32/" + name for name in
       ("WeaselServer.exe", "WeaselDeployer.exe", "rime.dll", "WinSparkle.dll")}}
if (enh / "rime.dll").exists():
    amd64.update({
        "rime.dll": "ime-enhanced/rime.dll",
        "data/rime_ice.schema.yaml": "ime-enhanced/rime_ice.schema.yaml",
        "ime-ort-runtime/onnxruntime.dll": "ime-enhanced/ime-ort-runtime/onnxruntime.dll",
        "data/ime-ort-model/lm_step.ort": "ime-enhanced/ime-ort-model/lm_step.ort",
        "data/ime-ort-model/vocab.tsv": "ime-enhanced/ime-ort-model/vocab.tsv",
        "data/ime-ort-model/engine.sha256": "ime-enhanced/ime-ort-model/engine.sha256",
    })
def sha(file):
    return hashlib.sha256(file.read_bytes()).hexdigest().upper()
manifest = {arch: {name: sha(out / rel) for name, rel in files.items()}
            for arch, files in (("amd64", amd64), ("x86", x86))}
if (enh / "rime.dll").exists():
    marker = (enh / "ime-ort-model/engine.sha256").read_text(encoding="utf-8-sig").strip().upper()
    if marker != manifest["amd64"]["rime.dll"]:
        raise ValueError("Enhanced engine manifest does not match the compiled DLL")
shutil.copyfile(root / "presets/installer/Verify-Install.ps1", out / "Verify-Install.ps1")
(out / "verify-payload-hashes.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
