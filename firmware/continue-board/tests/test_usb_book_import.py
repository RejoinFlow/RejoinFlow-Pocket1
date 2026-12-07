"""Host-only checks for the V3 USB book import CLI."""

import base64
from hashlib import sha256
from io import BytesIO
import json
import os
from pathlib import Path
import runpy
import unittest
from unittest.mock import patch
from zipfile import ZipFile

TOOL = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/usb-book-import.py"))
Client = TOOL["SerialBookImport"]
BookImportError = TOOL["BookImportError"]
EXPECTED_ID = "aca704305184"
DIGEST = "0" * 64


def protocol(state="idle", offset=0, size=0, ok=True, version=1):
    return {"type": "tfBook", "version": version, "ok": ok, "state": state, "offset": offset, "size": size}


def device(board="continue-v3-non-touch", firmware="1.0.162", hardware_id=EXPECTED_ID):
    return {"type": "status", "board": board, "firmware": firmware, "hardwareId": hardware_id}


class FakeSerial:
    def __init__(self, exchanges):
        self.exchanges = list(exchanges)
        self.data = bytearray()

    @property
    def in_waiting(self):
        return len(self.data)

    def write(self, data):
        assert self.exchanges, f"Unexpected command {data[:48]!r}"
        command, responses = self.exchanges.pop(0)
        assert data == command + b"\n", f"Expected {command[:48]!r}, got {data[:48]!r}"
        for response in responses:
            if isinstance(response, dict):
                self.data.extend(b"CB1 " + json.dumps(response).encode("ascii") + b"\r\n")
            else:
                self.data.extend(response)
        return len(data)

    def read(self, count):
        count = min(7, count)
        result = bytes(self.data[:count])
        del self.data[:count]
        return result


class UsbBookClientTest(unittest.TestCase):
    def test_large_atlas_reads_only_from_continue_card_root(self):
        default = Path(__file__).resolve().parents[1] / "assets/reader-font-28.bin"
        path = Path(os.environ.get("CB_TEST_LARGE_FONT", default))
        if not path.is_file():
            self.skipTest("native 28 px asset is unavailable")
        expected = TOOL["FONT_ASSETS"]["reader-font-28.bin"]
        source, = TOOL["source_files"]([path])
        data, checksum = source.read()
        self.assertEqual((len(data), checksum), expected)
        zip_data = BytesIO()
        with ZipFile(zip_data,"w") as archive:
            archive.writestr("Continue/reader-font-28.bin", data)
        with ZipFile(zip_data) as archive:
            source, = TOOL["kit_files"](archive)
            self.assertEqual(source.read()[1], checksum)
        zip_data = BytesIO()
        with ZipFile(zip_data,"w") as archive:
            archive.writestr("Continue/Inbox/reader-font-28.bin", data)
        with ZipFile(zip_data) as archive, self.assertRaises(BookImportError):
            TOOL["kit_files"](archive)

    def test_target_check_is_exact_and_replies_handle_fragmented_status_and_metrics(self):
        connection = FakeSerial([(b"\nCB1 status",
                                  [b'CB1 {"type":"status",garbled\n', b"CB_METRIC test\n", protocol(), device()])])
        self.assertEqual(Client(connection).identify(EXPECTED_ID)["firmware"], "1.0.162")
        for status in [device(board="continue"), device(firmware="1.0.161"),
                       device(hardware_id="aca704305111"), device(firmware=True)]:
            with self.subTest(status=status), self.assertRaises(BookImportError):
                Client(FakeSerial([(b"\nCB1 status", [status])])).identify(EXPECTED_ID)

    def test_identify_retries_a_readonly_wake_probe(self):
        client = Client(FakeSerial([]))
        timeout = TOOL["SerialReplyTimeout"]("missed wake probe")
        with patch.object(client, "request", side_effect=[timeout, device()]) as request:
            self.assertEqual(client.identify(EXPECTED_ID)["firmware"], "1.0.162")
            self.assertEqual([call.args for call in request.call_args_list],
                             [("\nCB1 status", "status", 3), ("\nCB1 status", "status", 3)])

    def test_begin_waits_for_the_background_indexer(self):
        client = Client(FakeSerial([]))
        replies = [protocol("busy", ok=False), protocol("busy", ok=False),
                   protocol("receiving", 0, 3)]
        with patch.object(client, "request", side_effect=replies), \
             patch("time.monotonic", side_effect=[0, 12]), patch("time.sleep"):
            reply = client.command(f"begin novel.txt 3 {DIGEST}", {"receiving"}, 180, retry_busy=True)
        self.assertEqual(reply["state"], "receiving")

    def test_1024_byte_limit_and_ack_corresponding_to_each_chunk(self):
        data = bytes(range(256)) * 4 + b"end"
        size = len(data)
        digest = sha256(data).hexdigest()
        connection = FakeSerial([
            (f"tf-book begin Test.EPUB {size} {digest}".encode(), [protocol("receiving", 0, size)]),
            (b"tf-book chunk 0 " + base64.b64encode(data[:1024]),
             [b'CB1 {"type":"tfBook",garbled\n', device(), protocol("receiving", 1024, size)]),
            (b"tf-book chunk 1024 ZW5k", [protocol("receiving", size, size)]),
            (b"tf-book commit", [protocol("committed", size, size)]),
        ])
        self.assertEqual(Client(connection).transfer("Test.EPUB", data, digest)["state"], "committed")
        self.assertEqual(connection.exchanges, [])

    def test_resume_tail_and_already_present_are_idempotent(self):
        data = b"xyz"
        begin = f"tf-book begin a.txt 3 {DIGEST}".encode()
        for receipt, tail in [
            (protocol("receiving", 2, 3),
             [(b"tf-book chunk 2 eg==", [protocol("receiving", 3, 3)]),
              (b"tf-book commit", [protocol("committed", 3, 3)])]),
            (protocol("already_present", 3, 3), []),
        ]:
            connection = FakeSerial([(begin, [receipt]), *tail])
            self.assertEqual(Client(connection).transfer("a.txt", data, DIGEST)["offset"], 3)
            self.assertEqual(connection.exchanges, [])

    def test_only_explicit_busy_retries_the_same_operation(self):
        begin = f"tf-book begin a.txt 3 {DIGEST}".encode()
        chunk = b"tf-book chunk 0 eHl6"
        commit = b"tf-book commit"
        connection = FakeSerial([
            (begin, [protocol("busy", ok=False)]),
            (begin, [protocol("receiving", 0, 3)]),
            (chunk, [protocol("busy", 0, 3, ok=False)]),
            (chunk, [protocol("receiving", 3, 3)]),
            (commit, [protocol("busy", 3, 3, ok=False)]),
            (commit, [protocol("committed", 3, 3)]),
        ])
        with patch("time.sleep") as sleep:
            self.assertEqual(Client(connection).transfer("a.txt", b"xyz", DIGEST)["state"], "committed")
            self.assertEqual(sleep.call_count, 3)
        self.assertEqual(connection.exchanges, [])

    def test_rejection_and_mismatched_chunk_never_commit_or_abort(self):
        begin = f"tf-book begin a.txt 3 {DIGEST}".encode()
        for ack in [protocol("receiving", 1, 3), protocol("hash_mismatch", ok=False)]:
            connection = FakeSerial([(begin, [protocol("receiving", 0, 3)]),
                                     (b"tf-book chunk 0 eHl6", [ack])])
            with self.assertRaises(BookImportError):
                Client(connection).transfer("a.txt", b"xyz", DIGEST)
            self.assertEqual(connection.exchanges, [])

    def test_no_write_on_filename_command_injection_and_protocol_validation(self):
        connection = FakeSerial([])
        for name in ["../a.txt", "a b.txt", "book.pdf", "bad.txt\nCB1 status", "a" * 96 + ".txt"]:
            with self.subTest(name=name), self.assertRaises(BookImportError):
                Client(connection).transfer(name, b"xyz", DIGEST)
        for bad in [protocol(version=True), protocol(size=1), protocol(offset=-1),
                    protocol("receiving", 0, 0), b"CB1 {invalid\n"]:
            with self.assertRaises(BookImportError):
                Client(FakeSerial([(b"tf-book status", [bad])])).command("status", {"idle", "receiving"})

    def test_timeout_is_not_treated_as_commit(self):
        connection = FakeSerial([(b"tf-book commit", [])])
        with self.assertRaisesRegex(BookImportError, "Timed out"):
            Client(connection).command("commit", {"committed"}, 0.002)
        self.assertEqual(connection.exchanges, [])

    def test_kit_destinations_order_duplicates_and_digest_validation(self):
        payload = BytesIO()
        with ZipFile(payload, "w") as archive:
            archive.writestr("Continue/Inbox/story.TXT", b"test")
            archive.writestr("Continue/reader-font.bin", bytes(TOOL["FONT_ASSETS"]["reader-font.bin"][0]))
            archive.writestr("reader-font-LICENSE.txt", b"ignored")
        with ZipFile(payload) as archive:
            sources = TOOL["ordered_sources"](TOOL["kit_files"](archive))
            self.assertEqual([source.name for source in sources], ["reader-font.bin", "story.TXT"])
            with self.assertRaisesRegex(BookImportError, "font digest"):
                sources[0].read()
            self.assertEqual(sources[1].read(), (b"test", sha256(b"test").hexdigest()))

        for names in [("Continue/Inbox/A.txt", "Continue/Inbox/a.TXT"), ("Continue/Inbox/../a.txt",),
                      ("Continue/Inbox/reader-font.bin",), ("Continue/recordings/private.txt",)]:
            unsafe = BytesIO()
            with ZipFile(unsafe, "w") as archive:
                for name in names:
                    archive.writestr(name, b"x")
            with ZipFile(unsafe) as archive, self.assertRaises(BookImportError):
                TOOL["ordered_sources"](TOOL["kit_files"](archive))


if __name__ == "__main__":
    unittest.main()
