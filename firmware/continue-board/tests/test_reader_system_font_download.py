"""Check the production downloader's bounded staging and publish gates."""

import os
from pathlib import Path
from shutil import which
from subprocess import run
from tempfile import TemporaryDirectory

tests = Path(__file__).resolve().parent
fw = tests.parent
root = fw.parents[1]
idf = Path(os.environ.get("IDF_PATH", "D:/esp-idf/.espressif/v5.5.4/esp-idf"))
gcc = which("gcc") or "C:/msys64/ucrt64/bin/gcc.exe"

with TemporaryDirectory() as directory:
    binary = Path(directory) / "reader-system-font-download-test.exe"
    includes = [tests / "http-stubs", tests / "live-stubs", tests / "stubs", tests / "media-stubs",
                fw / "main", root / "firmware/hardware-test/main", idf / "components/json/cJSON"]
    sources = [tests / "reader-system-font-download-test.c", tests / "host_runtime.c"]
    run([gcc, "-std=c17", "-Wall", "-Wextra", "-Werror", "-DCB_BOARD_V3_NON_TOUCH=1", "-DCB_TEST_LOCKS",
         *[f"-I{directory}" for directory in includes], *sources, "-lbcrypt", "-lcrypt32", "-o", binary], check=True)
    for case in ("installed", "verifying", "low-space", "length", "truncated", "bad-readback", "rec", "success", "tf-fallback", "tf-existing", "tf-swap"):
        run([binary, case], check=True)
