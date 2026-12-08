"""Resolve Git tags to Windows installer versions and prepare release notes."""

import argparse
import os
import re
from pathlib import Path

VERSION_PART = r"(?:0|[1-9][0-9]{0,4})"
STABLE_TAG = re.compile(
    rf"v?({VERSION_PART})\.({VERSION_PART})\.({VERSION_PART})"
)
CHANGELOG_ANCHOR = re.compile(r'^<a name="([^"]+)"></a>\s*$', re.MULTILINE)


def version_from_tag(tag):
    match = STABLE_TAG.fullmatch(tag)
    if not match or any(int(part) > 65535 for part in match.groups()):
        raise ValueError(f"Expected a release tag like 0.17.5, got {tag!r}")
    return match.groups()


def notes_for_version(changelog, version):
    anchors = list(CHANGELOG_ANCHOR.finditer(changelog))
    for index, anchor in enumerate(anchors):
        if anchor[1] != version:
            continue
        end = anchors[index + 1].start() if index + 1 < len(anchors) else len(changelog)
        notes = changelog[anchor.end() : end].strip()
        if notes:
            return notes + "\n"
    return (
        f"Kulahala fork 的小狼毫 {version} 正式版。\n\n"
        f"请在下方 Assets 下载 `weasel-{version}.0-installer.exe`。\n"
    )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("tag")
    parser.add_argument("--github-env", type=Path)
    parser.add_argument("--notes", type=Path)
    args = parser.parse_args()

    try:
        parts = version_from_tag(args.tag)
    except ValueError as error:
        parser.error(str(error))
    version = ".".join(parts)

    if args.github_env:
        with args.github_env.open("a", encoding="utf-8", newline="\n") as env_file:
            for name, part in zip(("VERSION_MAJOR", "VERSION_MINOR", "VERSION_PATCH"), parts):
                env_file.write(f"{name}={part}\n")
            env_file.write(f"WEASEL_VERSION={version}\nWEASEL_BUILD=0\n")

    if args.notes:
        source = Path(os.environ.get("GITHUB_WORKSPACE", ".")) / "CHANGELOG.md"
        changelog = source.read_text(encoding="utf-8-sig")
        args.notes.write_text(notes_for_version(changelog, version), encoding="utf-8")

    print(version)


if __name__ == "__main__":
    main()
