"""Publish stable update metadata only after the official release asset exists."""
import argparse
import base64
import json
import subprocess
from datetime import datetime
from email.utils import format_datetime
from xml.etree import ElementTree as ET
from weasel_release import version_from_tag

SPARKLE = "http://www.andymatuschak.org/xml-namespaces/sparkle"
ET.register_namespace("sparkle", SPARKLE)


def updated_feed(source, repo, tag, released):
    version = ".".join(version_from_tag(tag))
    if released.get("isDraft") or released.get("isPrerelease") or released.get("tagName") != tag:
        raise ValueError("Not the expected published stable release")
    expected = "weasel-" + version + ".0-installer.exe"
    assets = [a for a in released["assets"] if a["name"] == expected and a["size"] > 0]
    if len(assets) != 1:
        raise ValueError("Missing or ambiguous release installer")
    url = f"https://github.com/{repo}/releases/download/{tag}/{expected}"
    root = ET.fromstring(source)
    channel = root.find("channel")
    if channel is None:
        raise ValueError("Malformed appcast")
    target = tuple(map(int, version.split(".")))
    for item in channel.findall("item"):
        enclosure = item.find("enclosure")
        if enclosure is not None:
            current = enclosure.get("{" + SPARKLE + "}version", "")
            if current and tuple(map(int, version_from_tag(current))) > target:
                raise ValueError("Refusing to downgrade a newer stable feed")
        channel.remove(item)
    item = ET.SubElement(channel, "item")
    ET.SubElement(item, "title").text = "小狼毫 " + version
    ET.SubElement(item, "{" + SPARKLE + "}releaseNotesLink").text = f"https://github.com/{repo}/releases/tag/{tag}"
    ET.SubElement(item, "pubDate").text = format_datetime(datetime.fromisoformat(released["publishedAt"].replace("Z", "+00:00")), usegmt=True)
    ET.SubElement(item, "enclosure", {"url": url, "{" + SPARKLE + "}version": version,
                                       "length": str(assets[0]["size"]), "type": "application/octet-stream"})
    ET.indent(root, space="  ")
    return ET.tostring(root, encoding="utf-8", xml_declaration=True) + b"\n"


def gh(*args, input=None):
    return json.loads(subprocess.check_output(["gh", *args], input=input))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--repo", required=True)
    parser.add_argument("--tag", required=True)
    args = parser.parse_args()
    if args.repo != "Kulahala/weasel":
        raise ValueError("This appcast only belongs to Kulahala/weasel")
    release = gh("release", "view", args.tag, "-R", args.repo, "--json",
                 "tagName,isDraft,isPrerelease,publishedAt,assets")
    path = f"repos/{args.repo}/contents/update/appcast.xml"
    current = gh("api", path + "?ref=master")
    new = updated_feed(base64.b64decode(current["content"]), args.repo, args.tag, release)
    if new == base64.b64decode(current["content"]):
        print("Stable appcast already current")
        return
    body = {"message": f"Publish {args.tag} in stable update feed", "branch": "master",
            "sha": current["sha"], "content": base64.b64encode(new).decode("ascii")}
    result = gh("api", "--method", "PUT", path, "--input", "-", input=json.dumps(body).encode())
    print("Published appcast commit", result["commit"]["sha"])


if __name__ == "__main__":
    main()
