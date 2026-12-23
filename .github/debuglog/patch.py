#!/usr/bin/env python3
"""Adds crash logging to the checked-out source. Run from the repository root.
Stops the build with an error if the expected code is not found."""
import re
import shutil
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def fail(message):
    sys.exit("debuglog patch failed: " + message)


def patch_main():
    main = Path("base/main.cpp")
    if not main.is_file():
        fail("base/main.cpp not found")
    src = main.read_text(encoding="utf-8")
    shutil.copy(HERE / "debuglog.h", "base/debuglog.h")
    if '"base/debuglog.h"' in src:
        return

    src, count = re.subn(r'(\bscummvm_main\s*\([^;{)]*\)\s*\{[^\n]*\n)',
                         r'\1\tDebugLog::install();\n', src, count=1)
    if count != 1:
        fail("scummvm_main() definition not found in base/main.cpp")

    first = re.search(r'^#include\b', src, re.M)
    if not first:
        fail("no #include in base/main.cpp")
    src = src[:first.start()] + '#include "base/debuglog.h"\n' + src[first.start():]
    main.write_text(src, encoding="utf-8")
    print("patched base/main.cpp")


def patch_android():
    java_dir = Path("backends/platform/android/org/scummvm/scummvm")
    if not java_dir.is_dir():
        fail(f"{java_dir} not found")
    shutil.copy(HERE / "DebugLogProvider.java", java_dir)

    manifests = [p for p in Path("dists/android").rglob("AndroidManifest.xml*")
                 if "</application>" in p.read_text(encoding="utf-8")]
    if not manifests:
        fail("AndroidManifest.xml not found under dists/android")

    provider = ('    <provider\n'
                '            android:name="org.scummvm.scummvm.DebugLogProvider"\n'
                '            android:authorities="${applicationId}.debuglog"\n'
                '            android:exported="false" />\n'
                '    </application>')
    for manifest in manifests:
        xml = manifest.read_text(encoding="utf-8")
        if "DebugLogProvider" not in xml:
            manifest.write_text(xml.replace("</application>", provider, 1), encoding="utf-8")
            print("patched", manifest)


if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.argv[1] not in ("android", "ios"):
        fail("usage: patch.py android|ios")
    patch_main()
    if sys.argv[1] == "android":
        patch_android()
