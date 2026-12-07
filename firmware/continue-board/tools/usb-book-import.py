"""Transfer explicit TXT/EPUB files to a V3 device's mounted TF card over USB."""

import argparse
import base64
from contextlib import ExitStack
from dataclasses import dataclass
from hashlib import sha256
import json
from pathlib import Path
import re
import sys
import time
from typing import BinaryIO, Callable
from zipfile import BadZipFile, ZipFile

BOARD = "continue-v3-non-touch"
MIN_FIRMWARE = (1, 0, 162)
PORT_SPEED = 115200
CHUNK_BYTES = 1024
SOURCE_MAX = 20 * 1024 * 1024
SYSTEM_FONT = "reader-system-28.bin"
MAX_REPLY = 32768
FONT_ASSETS = {
    "reader-font.bin": (2097160, "cdc223febbf6e7cd1c2c785cf7241fc8444d236958620b859c4a6b28d44282ca"),
    "reader-font-24.bin": (4718600, "0de0c20e7c5cc6d6fa16fa4c31604a406fd71f0fb085c708e63b0868222ce800"),
    "reader-font-28.bin": (7340040, "63a36c23aeef690534a6f6d7fce20559e731274cc63f5ad5d56692030b3c30ae"),
}
SUCCESS = {"idle", "receiving", "committed", "already_present", "aborted"}
FAILURE = {"invalid", "busy", "no_card", "no_space", "conflict", "offset_mismatch",
           "io_error", "hash_mismatch", "inactive"}


class BookImportError(RuntimeError):
    """The operation or its durable result could not be verified."""


class SerialReplyTimeout(BookImportError):
    """A complete reply did not arrive before the requested deadline."""


def require(condition, description):
    if not condition:
        raise BookImportError(description)


def font_pin(name):
    if name != SYSTEM_FONT:
        return FONT_ASSETS.get(name)
    header = Path(__file__).resolve().parents[1] / "main/reader_system_font.generated.h"
    text = header.read_text(encoding="ascii")
    size = re.search(r'^#define CB_READER_SYSTEM_FONT_BYTES ([0-9]+)u?$', text, re.M)
    digest = re.search(r'^#define CB_READER_SYSTEM_FONT_SHA "([0-9a-f]{64})"$', text, re.M)
    require(size and digest, "Missing pinned V3 system font metadata")
    return int(size[1]), digest[1]


def verify_name(name):
    if name in FONT_ASSETS or name == SYSTEM_FONT:
        return
    require(re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,95}", name)
            and name.lower().endswith((".txt", ".epub")), f"Unsupported file name: {name!r}")


def verify_size(name, size):
    require(0 < size <= SOURCE_MAX, f"Unsupported size for {name}: {size}")
    pin = font_pin(name)
    if pin:
        require(size == pin[0], "Unexpected reader font size")


@dataclass(frozen=True)
class Source:
    name: str
    size: int
    open_file: Callable[[], BinaryIO]

    def read(self):
        with self.open_file() as file:
            data = file.read(self.size + 1)
        require(len(data) == self.size, f"Source size changed while reading {self.name}")
        digest = sha256(data).hexdigest()
        pin = font_pin(self.name)
        if pin:
            require(digest == pin[1], "Reader font digest does not match firmware")
        return data, digest


def source_files(files):
    sources = []
    for file in files:
        verify_name(file.name)
        require(file.is_file(), f"Not a regular source file: {file}")
        size = file.stat().st_size
        verify_size(file.name, size)
        sources.append(Source(file.name, size, lambda file=file: file.open("rb")))
    return sources


def kit_files(archive):
    sources = []
    for member in archive.infolist():
        if member.filename in ("Continue/", "Continue/Inbox/", "reader-font-LICENSE.txt"):
            continue
        relative = member.filename.removeprefix("Continue/")
        if relative in FONT_ASSETS and relative != member.filename:
            name = relative
        else:
            prefix = "Continue/Inbox/"
            require(member.filename.startswith(prefix), f"Unsupported kit entry: {member.filename!r}")
            name = member.filename[len(prefix):]
            require(name not in FONT_ASSETS, "Reader fonts belong in the Continue card root")
        verify_name(name)
        verify_size(name, member.file_size)
        require(not member.flag_bits & 1, f"Encrypted kit entry: {member.filename!r}")
        sources.append(Source(name, member.file_size, lambda member=member: archive.open(member)))
    return sources


def ordered_sources(sources):
    require(sources, "No book or reader font was selected")
    require(len({source.name.casefold() for source in sources}) == len(sources),
            "Multiple files have the same TF destination name")
    return sorted(sources, key=lambda source: font_pin(source.name) is None)


class SerialBookImport:
    def __init__(self, connection):
        self.connection = connection
        self.buffer = bytearray()

    def request(self, command, response_type, timeout):
        packet = command.encode("ascii") + b"\n"
        require(self.connection.write(packet) == len(packet), "Incomplete USB serial write")
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            end = self.buffer.find(b"\n")
            if end < 0:
                incoming = self.connection.read(max(1, min(self.connection.in_waiting, 4096)))
                self.buffer.extend(incoming)
                if self.buffer.find(b"\n") < 0:
                    require(len(self.buffer) <= MAX_REPLY, "USB response line exceeds its bounded size")
                continue
            require(end <= MAX_REPLY, "USB response line exceeds its bounded size")
            line = bytes(self.buffer[:end])
            del self.buffer[:end + 1]
            if not line.startswith(b"CB1 "):
                continue
            try:
                response = json.loads(line[4:])
            except (UnicodeError, ValueError):
                # ROM handoff and concurrent console output can truncate a line.
                # Discard it without issuing another transfer command.
                continue
            require(isinstance(response, dict), "Invalid CB1 reply object")
            if response.get("type") == response_type:
                return response
        raise SerialReplyTimeout(f"Timed out waiting for {response_type}; repeat the same file to verify or resume")

    def identify(self, expected_hardware_id=None):
        # The first read-only probe can arrive during USB wake. Retry only the
        # device status, never a transfer command with an unconfirmed reply.
        for attempt in range(4):
            try:
                status = self.request("\nCB1 status", "status", 3)
                break
            except SerialReplyTimeout:
                if attempt == 3:
                    raise
        require(status.get("board") == BOARD, "Selected port is not a V3 non-touch device")
        hardware_id = status.get("hardwareId")
        require(isinstance(hardware_id, str) and re.fullmatch(r"[0-9a-fA-F]{12}", hardware_id),
                "Device hardware identity is missing")
        if expected_hardware_id is not None:
            require(hardware_id.lower() == expected_hardware_id.lower(), "Selected device hardware identity changed")
        firmware = status.get("firmware")
        version = (re.fullmatch(r"([0-9]{1,4})\.([0-9]{1,4})\.([0-9]{1,4})", firmware)
                   if isinstance(firmware, str) else None)
        require(version and tuple(map(int, version.groups())) >= MIN_FIRMWARE,
                "Device firmware does not support USB book import")
        return status

    def command(self, argument, expected, timeout=8, retry_busy=False):
        busy_deadline = None
        while True:
            reply = self.request("tf-book " + argument, "tfBook", timeout)
            state, offset, size = reply.get("state"), reply.get("offset"), reply.get("size")
            require(type(reply.get("version")) is int and reply["version"] == 1
                    and type(reply.get("ok")) is bool and isinstance(state, str)
                    and type(offset) is int and type(size) is int and 0 <= offset <= size <= SOURCE_MAX,
                    "Invalid TF book protocol reply")
            if reply["ok"]:
                break
            require(state in FAILURE, "Unrecognized TF book failure state")
            if retry_busy and state == "busy":
                now = time.monotonic()
                if busy_deadline is None:
                    busy_deadline = now + min(timeout, 30)
                if now < busy_deadline:
                    time.sleep(0.06)
                    continue
            raise BookImportError(f"Device refused {argument.split()[0]}: {state}")
        require(state in SUCCESS and state in expected, f"Unexpected device reply: {state}")
        if state in ("idle", "aborted"):
            require(size == 0, "Inactive TF book reply describes a file")
        elif state in ("committed", "already_present"):
            require(0 < offset == size, "Successful TF book reply is incomplete")
        else:
            require(size > 0, "Active TF book reply describes an empty file")
        return reply

    def transfer(self, name, data, digest):
        size = len(data)
        verify_name(name)
        verify_size(name, size)
        require(re.fullmatch(r"[0-9a-f]{64}", digest), "Invalid source digest")
        begin = self.command(f"begin {name} {size} {digest}", {"already_present", "receiving"}, 180, retry_busy=True)
        offset = begin["offset"]
        require(begin["size"] == size, "Device acknowledged a different source size")
        if begin["state"] == "already_present":
            return begin
        while offset < size:
            chunk = data[offset:offset + CHUNK_BYTES]
            encoded = base64.b64encode(chunk).decode("ascii")
            reply = self.command(f"chunk {offset} {encoded}", {"receiving"}, retry_busy=True)
            offset += len(chunk)
            require(reply["offset"] == offset and reply["size"] == size, "Device acknowledged a different chunk offset")
        commit = self.command("commit", {"committed", "already_present"}, 180, retry_busy=True)
        require(commit["offset"] == size and commit["size"] == size, "Durable commit receipt has the wrong length")
        return commit


def open_serial(port):
    try:
        import serial
    except ModuleNotFoundError as error:
        raise BookImportError("PySerial is required; use the existing ESP-IDF Python environment") from error
    connection = serial.Serial(port=None, baudrate=PORT_SPEED, timeout=0.15, write_timeout=2)
    connection.dtr = connection.rts = False
    connection.port = port
    return connection


def emit(value):
    print(json.dumps(value, ensure_ascii=False, separators=(",", ":")), flush=True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="The selected serial device, e.g. COM19")
    parser.add_argument("--expected-hardware-id", help="Require a matching twelve-digit hardware ID")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--kit", type=Path, help="ZIP with Continue/Inbox books or a supported reader font at the Continue root")
    mode.add_argument("--file", type=Path, action="append", help="An explicit TXT/EPUB or supported reader font; repeat for several files")
    mode.add_argument("--system-font", type=Path, help="Install the verified V3 system font from a firmware build directory")
    mode.add_argument("--status", action="store_true", help="Read transfer and existing book-import status")
    mode.add_argument("--abort", action="store_true", help="Cancel the device's staged USB book transfer")
    args = parser.parse_args(argv)
    if args.expected_hardware_id and not re.fullmatch(r"[a-fA-F0-9]{12}", args.expected_hardware_id):
        parser.error("--expected-hardware-id must have twelve hex digits")

    try:
        with ExitStack() as stack:
            sources = []
            if args.kit:
                sources = ordered_sources(kit_files(stack.enter_context(ZipFile(args.kit))))
            elif args.file:
                sources = ordered_sources(source_files(args.file))
            elif args.system_font:
                sources = source_files([args.system_font / SYSTEM_FONT])
            connection = stack.enter_context(open_serial(args.port))
            connection.reset_input_buffer()
            client = SerialBookImport(connection)
            status = client.identify(args.expected_hardware_id)
            if args.abort:
                emit(client.command("abort", {"aborted"}))
                return 0
            transfer = client.command("status", {"idle", "receiving"})
            if args.status:
                emit({"firmware": status["firmware"], "transfer": transfer,
                      "storage": status.get("storage"), "reading": status.get("reading")})
                return 0
            for source in sources:
                if source.name == SYSTEM_FONT:
                    require(tuple(map(int, status["firmware"].split("."))) >= (1, 0, 252),
                            "V3 system font installation requires firmware 1.0.252 or later")
                data, digest = source.read()
                receipt = client.transfer(source.name, data, digest)
                emit({"file": source.name, "bytes": receipt["size"], "state": receipt["state"],
                      "shelfVerified": False})
        return 0
    except (OSError, BadZipFile, RuntimeError) as error:
        print(str(error), file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("Transfer interrupted; repeat the same file to verify or resume", file=sys.stderr)
        return 130


if __name__ == "__main__":
    raise SystemExit(main())
