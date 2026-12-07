"""Verify the production V3 reader font against its licensed 28 px source atlas."""

import os
from pathlib import Path
from shutil import which
from subprocess import run
from sys import executable
from tempfile import TemporaryDirectory
from zipfile import ZipFile

tests = Path(__file__).resolve().parent
fw = tests.parent
root = fw.parents[1]
idf = Path(os.environ.get("IDF_PATH", "D:/esp-idf/.espressif/v5.5.4/esp-idf"))
gcc = which("gcc") or "C:/msys64/ucrt64/bin/gcc.exe"

run([executable, fw / "tools/pack-reader-system-font.py", "--check"], check=True)
with TemporaryDirectory() as directory:
    path = Path(directory)
    reference = path / "source.bin"
    with ZipFile(root / "web/public/reader-font.zip") as archive:
        reference.write_bytes(archive.read("reader-font-28.bin"))
    binary = path / "reader-system-font-test.exe"
    includes = [tests / "stubs", tests / "media-stubs", fw / "main",
                root / "firmware/hardware-test/main", idf / "components/json/cJSON"]
    sources = [tests / "reader-system-font-test.c", tests / "host_runtime.c", tests / "tinfl-host.c",
               fw / "main/reader_system_font.c", fw / "main/book_decoder.c"]
    run([gcc, "-std=c17", "-Wall", "-Wextra", "-Werror", "-DCB_BOARD_V3_NON_TOUCH=1",
         "-DCB_TEST_LOCKS", *[f"-I{directory}" for directory in includes],
         *sources, "-lbcrypt", "-lcrypt32", "-o", binary], check=True)
    for media in ("internal", "tf"):
        run([binary, root / "web/public/reader-system-28.bin", reference, media], check=True)
