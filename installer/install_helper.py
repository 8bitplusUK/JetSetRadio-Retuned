#!/usr/bin/env python3
"""Helpers for install.sh and update.sh (Linux). Standard library only.

  fetch <url> <sha256> <downloads dir> <into dir> [<top folder>]
      Downloads a pinned file once (kept in <downloads dir>), checks its SHA-256, unpacks a .zip
      or .tar.gz into <into dir> (once: a stamp file marks it) and prints the unpacked folder.
  stamp <root> <hash list>
      Gives every source file whose content changed since the last build (or every file, with no
      list yet) the current time, so the build recompiles it, and every other one a fixed old date:
      an update's files carry the release's dates, older or newer than the build. The list keeps
      only the unchanged files until the build has succeeded. Prints how many it stamped.
  save-hashes <root> <hash list>
      Records the SHA-256 of every source file (after a successful build).
  game-toml <source toml> <dest toml>
      Copies the port's config with the boot file path pointing beside the game.
  set-disc <settings file> <disc path>
      Writes "disc = <path>" into the game's settings, keeping every other line.
  get-disc <settings file>
      Prints the disc path from the settings, if any.
  release
      Reads GitHub's list of releases (or one release) from stdin and prints the newest tag that
      ends in "-linux".
  newer <a> <b>
      Exit status 0 when version a is newer than version b ("v1.3.1-linux" > "1.3.0").
  unzip <zip> <into dir>
      Unpacks a zip and prints the folder holding install.sh (GitHub adds one top folder).
  cmake-version <CMakeLists.txt>
      Prints the project version.
"""
import hashlib
import json
import os
import re
import shutil
import sys
import tarfile
import time
import urllib.request
import zipfile

SOURCE_DIRS = ("src", "game", "frontend", "installer", "dreamcomp")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch(url, want, downloads, into, top=""):
    want = want.lower()
    target = os.path.join(into, top) if top else into
    stamp = os.path.join(target, ".installed-" + want[:12])
    if os.path.exists(stamp):
        print(target)
        return 0
    os.makedirs(downloads, exist_ok=True)
    dest = os.path.join(downloads, url.rsplit("/", 1)[1])
    if not (os.path.exists(dest) and sha256(dest) == want):
        print(f"   Downloading {url.rsplit('/', 1)[1]}...", file=sys.stderr)
        req = urllib.request.Request(url, headers={"User-Agent": "jetsetradio-installer"})
        try:
            with urllib.request.urlopen(req, timeout=60) as r, open(dest, "wb") as f:
                shutil.copyfileobj(r, f)
        except Exception as e:  # noqa: BLE001 - reported to the player
            print(f"could not download {url}: {e}", file=sys.stderr)
            return 1
        got = sha256(dest)
        if got != want:
            os.remove(dest)
            print(f"the download of {url} is not the expected file (SHA-256 {got})", file=sys.stderr)
            return 1
    if os.path.isdir(target):
        shutil.rmtree(target)
    os.makedirs(into, exist_ok=True)
    if dest.endswith(".zip"):
        with zipfile.ZipFile(dest) as z:
            z.extractall(into)
    else:
        with tarfile.open(dest) as t:
            t.extractall(into, filter="data") if hasattr(tarfile, "data_filter") else t.extractall(into)
    open(stamp, "w").close()
    print(target)
    return 0


def source_files(root):
    out = []
    for name in os.listdir(root):
        p = os.path.join(root, name)
        if os.path.isfile(p) and os.path.splitext(name)[1] in (".txt", ".cmake") and name != "version.txt":
            out.append(name)
    for d in SOURCE_DIRS:
        base = os.path.join(root, d)
        for dirpath, dirnames, filenames in os.walk(base):
            rel_dir = os.path.relpath(dirpath, root)
            if rel_dir.replace(os.sep, "/").startswith("game/extracted"):
                dirnames[:] = []
                continue
            dirnames[:] = [x for x in dirnames if x != "__pycache__"]
            for f in filenames:
                out.append(os.path.join(rel_dir, f))
    return out


def read_list(path):
    old = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.rstrip("\n")
                if " " in line:
                    h, rel = line.split(" ", 1)
                    old[rel] = h
    return old


def stamp_changed(root, hash_list):
    old = read_list(hash_list)
    now = time.time()
    past = 946684800  # 2000-01-01
    kept = []
    n = 0
    for rel in source_files(root):
        path = os.path.join(root, rel)
        h = sha256(path)
        if old.get(rel) != h:
            os.utime(path, (now, now))
            n += 1
        else:
            os.utime(path, (past, past))
            kept.append(f"{h} {rel}\n")
    with open(hash_list, "w", encoding="utf-8") as f:
        f.writelines(kept)
    print(n)
    return 0


def save_hashes(root, hash_list):
    with open(hash_list, "w", encoding="utf-8") as f:
        for rel in sorted(source_files(root)):
            f.write(f"{sha256(os.path.join(root, rel))} {rel}\n")
    return 0


def game_toml(src, dest):
    with open(src, encoding="utf-8") as f:
        text = f.read()
    text = re.sub(r'(?m)^path = "[^"]*"', 'path = "1ST_READ.BIN"', text)
    with open(dest, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return 0


def set_disc(settings, disc):
    if os.path.exists(settings):
        with open(settings, encoding="utf-8") as f:
            lines = [l.rstrip("\n") for l in f if not re.match(r"^\s*disc\s*=", l)]
    else:
        os.makedirs(os.path.dirname(settings), exist_ok=True)
        lines = ["# dreamcomp settings. Edited by the game's menus; safe to edit by hand while the",
                 "# game is closed. Delete the file to return to the defaults."]
    lines.append(f"disc = {disc}")
    with open(settings, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    return 0


def get_disc(settings):
    if os.path.exists(settings):
        disc = ""
        with open(settings, encoding="utf-8") as f:
            for line in f:
                m = re.match(r"^\s*disc\s*=\s*(.+)$", line)
                if m:
                    disc = m.group(1).strip()
        if disc:
            print(disc)
    return 0


def version_fields(s):
    m = re.search(r"\d+(\.\d+)*", s)
    return [int(x) for x in m.group(0).split(".")] if m else [0]


def newer(a, b):
    fa, fb = version_fields(a), version_fields(b)
    n = max(len(fa), len(fb))
    fa += [0] * (n - len(fa))
    fb += [0] * (n - len(fb))
    return 0 if fa > fb else 1


def release_tag():
    try:
        got = json.load(sys.stdin)
        tags = [r.get("tag_name", "") for r in (got if isinstance(got, list) else [got])]
        print(max((t for t in tags if t.endswith("-linux")), key=version_fields, default=""))
    except (ValueError, AttributeError):
        pass
    return 0


def unzip(zpath, into):
    # Each file keeps its date from the zip, as Windows' unzip does. Extracted with today's date,
    # every file would look newer than the build, and an update would recompile the whole game;
    # with the release's dates, only files whose content changed are rebuilt (install.sh stamps
    # those by their SHA-256).
    with zipfile.ZipFile(zpath) as z:
        z.extractall(into)
        for info in z.infolist():
            path = os.path.join(into, info.filename)
            if os.path.exists(path) and not info.is_dir():
                t = time.mktime(info.date_time + (0, 0, -1))
                os.utime(path, (t, t))
    tops = [d for d in os.listdir(into) if os.path.isdir(os.path.join(into, d))]
    if not os.path.exists(os.path.join(into, "install.sh")) and len(tops) == 1:
        print(os.path.join(into, tops[0]))
    else:
        print(into)
    return 0


def cmake_version(path):
    with open(path, encoding="utf-8") as f:
        m = re.search(r"project\(\S+ VERSION (\S+)", f.read())
    print(m.group(1) if m else "0.0.0")
    return 0


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    cmd, a = argv[1], argv[2:]
    if cmd == "fetch":
        return fetch(*a)
    if cmd == "stamp":
        return stamp_changed(*a)
    if cmd == "save-hashes":
        return save_hashes(*a)
    if cmd == "game-toml":
        return game_toml(*a)
    if cmd == "set-disc":
        return set_disc(*a)
    if cmd == "get-disc":
        return get_disc(*a)
    if cmd == "release":
        return release_tag()
    if cmd == "newer":
        return newer(*a)
    if cmd == "unzip":
        return unzip(*a)
    if cmd == "cmake-version":
        return cmake_version(*a)
    print(f"unknown command {cmd}", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
