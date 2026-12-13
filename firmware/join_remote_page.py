"""join_remote_page.py: puts the page that the car serves to a phone in one file: its frame (remote.html), the control that it
shares with the public site (web/site/remote.css and web/site/js/remote.js) and its connection (remote_page.js).
PlatformIO runs it before each build of test_bench and puts the compressed page inside the program, so there is no copy in the
repository that could be older than the control. tools/host/fake_remote.py serves what join() gives.

Usage, only to look at it:  python firmware/join_remote_page.py OUTPUT.html
"""
import gzip
import os
import sys

BENCH, SITE = ("src", "test_bench"), ("..", "web", "site")
IMPORT = 'import { createRemote } from "../../../web/site/js/remote.js";\n'  # in the page the control is in the same script


def read(firmware, *path):
    with open(os.path.join(firmware, *path), encoding="utf-8") as f:
        return f.read().replace("\r\n", "\n")


def join(firmware):
    """The page, in bytes."""
    page = read(firmware, *BENCH, "remote.html")
    link = read(firmware, *BENCH, "remote_page.js")
    if link.count(IMPORT) != 1:
        raise SystemExit("join_remote_page: remote_page.js has to import the control with exactly: " + IMPORT)
    for mark, text in (("/*[remote.css]*/\n", read(firmware, *SITE, "remote.css")),
                       ("//[remote.js]\n", read(firmware, *SITE, "js", "remote.js")),
                       ("//[remote_page.js]\n", link.replace(IMPORT, ""))):
        if page.count(mark) != 1 or "</script" in text or "</style" in text:
            raise SystemExit(f"join_remote_page: {mark.strip()} does not fit in remote.html")
        page = page.replace(mark, text)
    return page.encode()


def pack(page):
    """As it travels: the same page always gives the same bytes."""
    return gzip.compress(page, 9, mtime=0)


def before_build(env):
    target = env.subst("$PROJECT_DIR/.pio/remote.html.gz")  # platformio.ini puts this file in the program
    packed = pack(join(env.subst("$PROJECT_DIR")))
    os.makedirs(os.path.dirname(target), exist_ok=True)
    with open(target, "wb") as f:
        f.write(packed)
    print(f"join_remote_page: {len(packed)} bytes on the air")


if "Import" in globals():  # PlatformIO
    Import("env")  # noqa: F821
    before_build(env)  # noqa: F821
elif __name__ == "__main__":
    with open(sys.argv[1], "wb") as f:
        f.write(join(os.path.dirname(os.path.abspath(__file__))))
