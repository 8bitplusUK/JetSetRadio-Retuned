"""Jet Set Radio installer helper: identify a Dreamcast disc image and extract its game program.

    python disc.py <image.gdi> <out 1ST_READ.BIN> <expected sha1> [program file, e.g. JET.BIN]

With a program file, that file is read instead of the boot file IP.BIN names (the PAL boot file
is only a loader for JET.BIN).

Prints one line of JSON: title, product, version, sha1 (of the plain boot program) and whether
it matched. The boot program is written only when it matches. Exit code 2: unreadable image.
Uses dcdisc from dreamcomp's engine (dreamcomp/engine/tools/dcdisc); standard library only.
"""
import hashlib
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "dreamcomp", "engine", "tools", "dcdisc"))

from dcdisc import open_image  # noqa: E402
from dcdisc.ipbin import parse_ipbin, read_ipbin  # noqa: E402
from dcdisc.iso9660 import Iso9660  # noqa: E402
from dcdisc.scramble import descramble  # noqa: E402


def main() -> int:
    image, out, want = sys.argv[1], sys.argv[2], sys.argv[3].lower()
    program = sys.argv[4] if len(sys.argv) > 4 else ""
    try:
        with open_image(image) as img:
            ip = parse_ipbin(read_ipbin(img))
            iso = Iso9660(img)
            try:
                data = iso.read_path("/" + program if program else ip.boot_filename)
            except FileNotFoundError:  # another game: named by its header below, never a match
                data = b""
    except Exception as e:  # any failure to read is reported the same way
        print(json.dumps({"error": f"{type(e).__name__}: {e}"}))
        return 2
    got = hashlib.sha1(data).hexdigest()
    if got != want and hashlib.sha1(descramble(data)).hexdigest() == want:
        data, got = descramble(data), want  # MIL-CD style scrambled boot file
    ok = got == want
    # Written only when it differs: an unchanged file keeps its date, so a second install (or an
    # update that does not change the translation) does not recompile everything.
    same = False
    if ok and os.path.isfile(out):
        with open(out, "rb") as f:
            same = f.read() == data
    if ok and not same:
        os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
        with open(out, "wb") as f:
            f.write(data)
    print(json.dumps({"title": ip.title.strip(), "product": ip.product_number.strip(),
                      "version": ip.product_version.strip(), "sha1": got, "ok": ok}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
