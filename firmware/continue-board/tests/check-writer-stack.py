"""Check the ESP32-S3 recording writer with the configured IDF build's actual GCC flags.

Run after configuring the firmware: python tests/check-writer-stack.py [build/idf]
The reported frames cover the recorder, storage adapters and LittleFS. ESP-IDF,
FatFS, indirect calls, and FreeRTOS task overhead must fit in the reserved headroom.
"""

import argparse
import json
import os
import re
import shlex
import subprocess
import tempfile
from pathlib import Path


BOARD = Path(__file__).resolve().parents[1]
SOURCES = ("main/recorder.c", "main/storage.c", "main/card_audio.c", "main/media.c",
           "main/live_pcm.c", "main/local_sparks_storage.c", "main/reading_context.c",
           "components/littlefs/lfs.c")
MIN_HEADROOM_BYTES = 2048
NODE = re.compile(r'^node: \{ title: "(.*?)" label: ".*?\\n(\d+) bytes \((.*?)\)"')
EDGE = re.compile(r'^edge: \{ sourcename: "(.*?)" targetname: "(.*?)"')


def compile_probe(entry, options, output):
    # Preserve quoted include paths, preprocessor strings and response files from CMake.
    if "arguments" in entry:
        command = list(entry["arguments"])
        command[command.index("-o") + 1] = str(output)
        i = command.index("-c")
        command[i:i + 1] = options
    else:
        prefix, tail = entry["command"].rsplit(" -o ", 1)
        _, source = tail.split(" -c ", 1)
        command = f'{prefix} {" ".join(options)} -o "{output}" {source}'
        if os.name != "nt":
            command = shlex.split(command)
    subprocess.run(command, cwd=entry["directory"], check=True)


def measure(build, temp):
    entries = {
        Path(entry["file"]).resolve(): entry
        for entry in json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    }
    frames, calls = {}, {}
    for relative_path in SOURCES:
        path = (BOARD / relative_path).resolve()
        entry = entries[path]
        name = path.name
        obj = temp / (name + ".o")
        if name == "recorder.c":
            macros = temp / "writer-macros.txt"
            compile_probe(entry, ["-dM", "-E"], macros)
            defines = macros.read_text(encoding="utf-8")
            if not re.search(r"^#define __XTENSA__\b", defines, re.MULTILINE):
                raise ValueError("The writer must be compiled by the target Xtensa compiler")
            capacity = int(re.search(r"^#define CB_AUDIO_WRITER_STACK_BYTES (\d+)$",
                                     defines, re.MULTILINE)[1])
        compile_probe(entry, ["-fcallgraph-info=su", "-c"], obj)
        for line in obj.with_suffix(".ci").read_text(encoding="utf-8").splitlines():
            if match := NODE.match(line):
                frames[match[1]] = (int(match[2]), match[3])
            elif match := EDGE.match(line):
                calls.setdefault(match[1], set()).add(match[2])
    return capacity, frames, calls


def check(build):
    with tempfile.TemporaryDirectory() as directory:
        capacity, frames, calls = measure(build, Path(directory))
    name = lambda node: node.rsplit(":", 1)[-1]  # GCC qualifies file-local functions.
    writer, = (node for node in frames if name(node) == "writer")
    reached = set()

    def longest(node, ancestors):
        if node in ancestors or frames[node][1] not in ("static", "dynamic,bounded"):
            raise ValueError(f"Cannot bound the stack for {node}")
        reached.add(name(node))
        tails = (longest(callee, ancestors | {node})
                 for callee in sorted(calls.get(node, ())) if callee in frames)
        size, path = max(tails, default=(0, ()))
        return size + frames[node][0], (node,) + path

    size, path = longest(writer, set())
    # Exercise both storage backends. A missing translation unit/call edge must fail.
    required = {"cb_storage_commit_reading", "cb_media_read_locked", "cb_media_write_locked",
                "hash_region", "lfs_file_write", "lfs_stat"}
    if "cb_local_spark_remember" in frames:
        required.add("cb_local_spark_remember")
    if missing := required - reached:
        raise ValueError(f"Missing storage paths in target compiler output: {sorted(missing)}")
    print(" -> ".join(f"{name(n)} ({frames[n][0]})" for n in path))
    room = capacity - size
    print(f"Writer project frames {size}/{capacity} bytes, remaining {room}, "
          f"required headroom {MIN_HEADROOM_BYTES}")
    return room >= MIN_HEADROOM_BYTES


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", nargs="?", type=Path, default=BOARD / "build" / "idf")
    raise SystemExit(0 if check(parser.parse_args().build) else 1)
