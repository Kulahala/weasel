# -*- coding: utf-8 -*-
"""Bundle upstream rime-ice (GPLv3) and Weasel presets into output/data."""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile


ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA_OUT = os.path.join(ROOT, "output", "data")


def copy_tree_contents(src_dir, dst_dir):
    os.makedirs(dst_dir, exist_ok=True)
    for root, dirs, files in os.walk(src_dir):
        rel_root = os.path.relpath(root, src_dir)
        target_root = dst_dir if rel_root == "." else os.path.join(dst_dir, rel_root)
        os.makedirs(target_root, exist_ok=True)
        for fname in files:
            shutil.copy2(os.path.join(root, fname), os.path.join(target_root, fname))


def patch_rime_ice_schema(path):
    if not os.path.isfile(path):
        return
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()

    # Defer single-letter completions before other Lua filters process them.
    # Keep scanning for Chinese entries that arrive late in the merged stream.
    filter_anchor = "    - lua_filter@*corrector"
    if filter_anchor not in text:
        filter_anchor = "    - lua_filter@*pin_cand_filter"
    filter_line = "    - lua_filter@*single_char_han_first"
    if filter_line not in text and filter_anchor in text:
        text = text.replace(filter_anchor, f"{filter_line}\n{filter_anchor}", 1)

    algebra_anchor = "    - erase/^ng$/"
    algebra_line = "    - derive/^q.+$/q/"
    if algebra_line not in text and algebra_anchor in text:
        idx = text.find("\n", text.find(algebra_anchor))
        if idx != -1:
            text = text[: idx + 1] + f"{algebra_line}\n" + text[idx + 1 :]

    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def configure_transposition(schema_path, dictionary_path):
    # Use only canonical readings, not the prism's abbreviated/fuzzy aliases.
    with open(dictionary_path, encoding="utf-8-sig") as f:
        syllables = set()
        for line in f:
            fields = line.rstrip("\r\n").split("\t")
            if not line.startswith("#") and len(fields) >= 2:
                if re.fullmatch(r"[a-z]{1,6}", fields[1]):
                    syllables.add(fields[1])
    if len(syllables) < 300:
        raise ValueError("Cannot load canonical syllables from the rime-ice dictionary")

    with open(schema_path, encoding="utf-8") as f:
        text = f.read()
    # Keep all normal ranking filters first; still apply traditionalization.
    anchor = "    - simplifier@emoji"
    if text.count(anchor) != 1:
        raise ValueError("Cannot locate the rime-ice simplifier chain")
    text = text.replace(anchor, "    - lua_filter@*weasel_transposition\n" + anchor, 1)
    text += (
        "\nweasel_transposition:\n"
        "  dictionary: rime_ice\n"
        "  enable_user_dict: false\n"
        "  enable_correction: false\n"
        "  enable_completion: false\n"
        '  syllables: "' + " ".join(sorted(syllables)) + '"\n'
    )
    with open(schema_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def bundle_arrow_symbols():
    # The shared-data fallback also satisfies older user dictionaries that
    # already import arrow_symbols but are missing the local companion file.
    name = "arrow_symbols"
    filename = name + ".dict.yaml"
    shutil.copy2(os.path.join(ROOT, "presets", filename), os.path.join(DATA_OUT, filename))

    dictionary_path = os.path.join(DATA_OUT, "rime_ice.dict.yaml")
    with open(dictionary_path, encoding="utf-8") as f:
        data = f.read()

    # Only edit the YAML header; dictionary rows below "..." are not YAML.
    header_end = re.search(r"(?m)^\.\.\.[ \t]*$", data)
    if not header_end:
        raise ValueError("Cannot locate the rime-ice dictionary header")
    header = data[: header_end.start()]
    anchors = list(re.finditer(r"(?m)^import_tables:[ \t]*(?:#.*)?$", header))
    if len(anchors) != 1:
        raise ValueError("Cannot locate the rime-ice import_tables list")
    if not re.search(r"(?m)^[ \t]+-[ \t]+arrow_symbols[ \t]*(?:#.*)?$", header):
        pos = anchors[0].end()
        data = data[:pos] + "\n  - arrow_symbols" + data[pos:]
        with open(dictionary_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(data)


def patch_default_yaml(path):
    if not os.path.isfile(path):
        return
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()

    old_tab_block = (
        "    # Tab / Shift+Tab 切换光标至下/上一个拼音\n"
        "    - { when: composing, accept: Shift+Tab, send: Shift+Left }\n"
        "    - { when: composing, accept: Tab, send: Shift+Right }\n"
        "    # Tab / Shift+Tab 翻页\n"
        "    # - { when: has_menu, accept: Shift+Tab, send: Page_Up }\n"
        "    # - { when: has_menu, accept: Tab, send: Page_Down }"
    )
    tab_bindings = (
        "    # Tab / Shift+Tab 翻页\n"
        "    - { when: has_menu, accept: Shift+Tab, send: Page_Up }\n"
        "    - { when: has_menu, accept: Shift+ISO_Left_Tab, send: Page_Up }\n"
        "    - { when: has_menu, accept: Tab, send: Page_Down }"
    )
    anchor = "    - { when: has_menu, accept: equal, send: Page_Down }"
    if old_tab_block in text:
        text = text.replace(old_tab_block, tab_bindings, 1)
    elif "\n    - { when: has_menu, accept: Tab, send: Page_Down }" not in text and anchor in text:
        text = text.replace(anchor, f"{anchor}\n{tab_bindings}", 1)

    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def bundle_dictionary_baseline():
    # Git's Contents API exposes blob IDs. Compute those from the shipped
    # public tables; normalize the Windows checkout's CRLF to Git's LF.
    names = ("8105", "base", "ext", "tencent", "others")
    rows = []
    for name in names:
        filename = name + ".dict.yaml"
        with open(os.path.join(DATA_OUT, "cn_dicts", filename), "rb") as f:
            content = f.read().replace(b"\r\n", b"\n")
        blob = f"blob {len(content)}\0".encode("ascii") + content
        rows.append(f"{filename} {hashlib.sha1(blob).hexdigest()}\n")
    with open(os.path.join(DATA_OUT, "rime-ice-public-tables.txt"), "w",
              encoding="ascii", newline="\n") as f:
        f.writelines(rows)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--src", help="Path to clean iDvel/rime-ice checkout")
    args = parser.parse_args()

    temp_dir = None
    src = args.src
    if not src:
        temp_dir = tempfile.mkdtemp(prefix="rime_ice_bundle_")
        src = os.path.join(temp_dir, "rime-ice")
        subprocess.run(
            ["git", "clone", "--depth", "1", "https://github.com/iDvel/rime-ice.git", src],
            check=True,
        )

    try:
        os.makedirs(DATA_OUT, exist_ok=True)

        # Copy GPLv3 license notice from rime-ice into output root for installer
        lic = os.path.join(src, "LICENSE")
        if os.path.isfile(lic):
            shutil.copy2(lic, os.path.join(ROOT, "output", "RIME-ICE-LICENSE.txt"))

        # Copy runtime config, schemas, dictionaries, and text tables (skip repo metadata & others/)
        for fname in os.listdir(src):
            fpath = os.path.join(src, fname)
            if not os.path.isfile(fpath):
                continue
            if fname.endswith((".yaml", ".txt")) and fname not in ("weasel.yaml", "README.md"):
                shutil.copy2(fpath, os.path.join(DATA_OUT, fname))

        for subdir in ("cn_dicts", "en_dicts", "lua", "opencc"):
            sdir = os.path.join(src, subdir)
            if os.path.isdir(sdir):
                copy_tree_contents(sdir, os.path.join(DATA_OUT, subdir))

        # Overlay single_char_han_first filter & tuning
        custom_lua = os.path.join(ROOT, "presets", "lua", "single_char_han_first.lua")
        if os.path.isfile(custom_lua):
            lua_dst = os.path.join(DATA_OUT, "lua", "single_char_han_first.lua")
            os.makedirs(os.path.dirname(lua_dst), exist_ok=True)
            shutil.copy2(custom_lua, lua_dst)

        patch_rime_ice_schema(os.path.join(DATA_OUT, "rime_ice.schema.yaml"))
        shutil.copy2(
            os.path.join(ROOT, "presets", "lua", "weasel_transposition.lua"),
            os.path.join(DATA_OUT, "lua", "weasel_transposition.lua"),
        )
        configure_transposition(
            os.path.join(DATA_OUT, "rime_ice.schema.yaml"),
            os.path.join(DATA_OUT, "cn_dicts", "8105.dict.yaml"),
        )
        patch_default_yaml(os.path.join(DATA_OUT, "default.yaml"))
        bundle_arrow_symbols()
        bundle_dictionary_baseline()
        copy_tree_contents(os.path.join(ROOT, 'presets', 'emoji-update'),
                           os.path.join(DATA_OUT, 'emoji-update'))

        # Include offline fallback autopair_rules.json in data directory
        rules_src = os.path.join(ROOT, "update", "autopair_rules.json")
        if os.path.isfile(rules_src):
            shutil.copy2(rules_src, os.path.join(DATA_OUT, "autopair_rules.json"))

        print("Bundled rime-ice + single_char_han_first preset into:", DATA_OUT)
    finally:
        if temp_dir:
            shutil.rmtree(temp_dir, ignore_errors=True)


if __name__ == "__main__":
    main()
