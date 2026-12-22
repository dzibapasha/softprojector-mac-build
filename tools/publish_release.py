#!/usr/bin/env python3
"""Publishes the build as a GitHub Release (what "Check for updates" in the program installs).
Standard library only, so it also works on a Mac of our own without the gh tool.
Usage: publish_release.py <repo> <tag> <commit> <title> <notes-file> <zip>   (token in GH_TOKEN)"""
import json, os, sys, urllib.request

repo, tag, commit, title, notes_file, zip_path = sys.argv[1:7]
token = os.environ["GH_TOKEN"]
headers = {"Authorization": "Bearer " + token, "Accept": "application/vnd.github+json",
           "User-Agent": "softprojector-build"}

body = json.dumps({"tag_name": tag, "target_commitish": commit, "name": title,
                   "body": open(notes_file, encoding="utf-8").read(), "make_latest": "true"}).encode()
req = urllib.request.Request(f"https://api.github.com/repos/{repo}/releases", data=body, headers=headers, method="POST")
release = json.load(urllib.request.urlopen(req))
print("release", release["id"], release["html_url"])

data = open(zip_path, "rb").read()
up = urllib.request.Request(
    f"https://uploads.github.com/repos/{repo}/releases/{release['id']}/assets?name=SoftProjector-mac.zip",
    data=data, headers=dict(headers, **{"Content-Type": "application/zip"}), method="POST")
asset = json.load(urllib.request.urlopen(up, timeout=600))
print("asset", asset["browser_download_url"], asset["size"])
