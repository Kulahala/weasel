"""Build native-AMD64-only schema from the already bundled Rime Ice schema."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil


def sha(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def add_settings(text: str) -> str:
    if any(key in text for key in ("ime_ort_trial_filter:", "translator/enable_long_correction")):
        raise ValueError("input schema already has an ORT engine overlay")
    match = re.search(r"(?m)^  filters:\n(?P<body>(?:^    [^\n]*\n)+)", text)
    if not match:
        raise ValueError("Rime Ice filter list not found")
    index = match.end("body")
    text = text[:index] + "    - ime_ort_trial_filter@ime_ort_trial_filter\n" + text[index:]
    block = re.search(r"(?m)^translator:\n(?P<body>(?:^(?:[ \t][^\n]*|#[^\n]*|)\n)+)", text)
    if not block:
        raise ValueError("Rime Ice main translator section not found")
    body = block["body"]
    if re.search(r"(?m)^  enable_long_correction:", body):
        raise ValueError("main translator already has long correction")
    body = re.sub(r"(?m)^  max_sentences:[^\n]*\n", "", body)
    head = block.start("body")
    text = (text[:head] + "  enable_long_correction: true\n  max_sentences: 5\n"
            + body + text[block.end("body"):])
    return text.rstrip() + "\n\nime_ort_trial_filter:\n  model: ime-ort-model/lm_step.ort\n"


def main() -> None:
    cli = argparse.ArgumentParser()
    cli.add_argument("--schema", type=Path, required=True)
    cli.add_argument("--assets", type=Path, required=True)
    cli.add_argument("--engine", type=Path, required=True)
    cli.add_argument("--destination", type=Path, required=True)
    args = cli.parse_args()
    engine_hash = sha(args.engine)
    expected = (args.assets / "engine.sha256").read_text(encoding="ascii").strip().lower()
    if not re.fullmatch(r"[a-f0-9]{64}", expected) or engine_hash != expected:
        raise ValueError(f"x64 engine marker does not match staged engine: {args.engine}")
    text = add_settings(args.schema.read_text(encoding="utf-8-sig"))
    args.destination.mkdir(parents=True, exist_ok=True)
    model = args.destination / "ime-ort-model"
    runtime = args.destination / "ime-ort-runtime"
    if model.exists() or runtime.exists():
        raise ValueError("destination must be fresh to avoid packaging stale files")
    shutil.copytree(args.assets / "model", model)
    shutil.copyfile(args.engine, args.destination / "rime.dll")
    (model / "engine.sha256").write_text(engine_hash + "\n", encoding="ascii", newline="\n")
    shutil.copytree(args.assets / "runtime", runtime)
    out_schema = args.destination / "rime_ice.schema.yaml"
    out_schema.write_text(text, encoding="utf-8", newline="\n")
    manifest = {
        "platform": "native-amd64",
        "librime": "1.18.0",
        "engine_sha256": engine_hash,
        "model_sha256": sha(model / "lm_step.ort"),
        "runtime_sha256": sha(runtime / "onnxruntime.dll"),
        "schema_sha256": sha(out_schema),
        "fallback": "Do not activate these files on x86, ARM64 or when the engine hash mismatches."
    }
    (args.destination / "engine-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n",
                                                           encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
