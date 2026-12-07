"""Run the real V3 USB command handler against isolated host FAT fixtures."""
import base64
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


TESTS = Path(__file__).resolve().parent
FIRMWARE = TESTS.parent
REPO = FIRMWARE.parents[1]
IDF = Path(os.environ.get("IDF_PATH", "D:/esp-idf/.espressif/v5.5.4/esp-idf"))
GCC = os.environ.get("CC") or shutil.which("gcc") or "C:/msys64/ucrt64/bin/gcc.exe"
FONT = FIRMWARE / "assets/reader-font.bin"
SYSTEM_FONT = REPO / "web/public/reader-system-28.bin"
SHARP_FONT = Path(os.environ.get("CB_TEST_SHARP_FONT", FIRMWARE / "assets/reader-font-24.bin"))
LARGE_FONT = Path(os.environ.get("CB_TEST_LARGE_FONT", FIRMWARE / "assets/reader-font-28.bin"))


def checksum(data):
    return hashlib.sha256(data).hexdigest()


def encoded(data):
    return base64.b64encode(data).decode("ascii")


def build(target):
    includes = (
        TESTS / "stubs",
        FIRMWARE / "main",
        REPO / "firmware/hardware-test/main",
        IDF / "components/json/cJSON",
    )
    subprocess.run(
        [GCC, "-pipe", "-std=c17", "-Wall", "-Wextra", "-Werror", "-DCB_TEST_LOCKS",
         "-DCB_BOARD_V3_NON_TOUCH=1", *(f"-I{item}" for item in includes),
         TESTS / "usb-tf-books-test-fixture.c", TESTS / "host_runtime.c",
         FIRMWARE / "main/usb_tf_books.c", FIRMWARE / "main/policy.c",
         "-lbcrypt", "-lcrypt32", "-o", target],
        check=True,
    )


class UsbTfBooksTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.compiler_dir = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.compiler_dir.cleanup)
        cls.executable = Path(cls.compiler_dir.name) / "usb-tf-books-test.exe"
        build(cls.executable)

    def setUp(self):
        self.fixture = tempfile.TemporaryDirectory()
        self.addCleanup(self.fixture.cleanup)
        root = Path(self.fixture.name)
        self.card = root / "card"
        self.inbox = self.card / "Inbox"
        for folder in ("Inbox", "tmp", "recordings", "books"):
            (self.card / folder).mkdir(parents=True, exist_ok=True)
        self.pending = self.card / "tmp/usb-book-v1.part"
        self.internal = root / "internal"
        for folder in ("tmp", "books", "recordings"):
            (self.internal / folder).mkdir(parents=True)
        self.system_pending = self.internal / "tmp/usb-reader-system-v1.part"
        self.system_font = self.internal / "books/system-reader-28.bin"
        self.internal_recording = self.internal / "recordings/local.pcm"
        self.internal_recording.write_bytes(b"internal original")
        self.internal_book = self.internal / "books/local.book"
        self.internal_book.write_bytes(b"internal shelf")
        self.recording = self.card / "recordings/original.pcm"
        self.recording.write_bytes(b"existing audio")
        self.shelf = self.card / "books/old.book"
        self.shelf.write_bytes(b"existing shelf")
        self.process = subprocess.Popen(
            [self.executable], cwd=root, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            encoding="ascii",
        )
        self.addCleanup(self.stop_process)

    def stop_process(self):
        self.process.stdin.close()
        self.process.stdout.close()
        try:
            status = self.process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
            raise
        self.assertEqual(status, 0)
        self.assertEqual(self.recording.read_bytes(), b"existing audio")
        self.assertEqual(self.shelf.read_bytes(), b"existing shelf")
        self.assertEqual(self.internal_recording.read_bytes(), b"internal original")
        self.assertEqual(self.internal_book.read_bytes(), b"internal shelf")

    def exchange(self, line):
        self.process.stdin.write(line + "\n")
        self.process.stdin.flush()
        reply = self.process.stdout.readline().strip()
        self.assertTrue(reply, f"no reply to {line[:72]}")
        return json.loads(reply.removeprefix("CB1 "))

    def command(self, line, state, *, offset=None, size=None):
        reply = self.exchange("tf-book " + line)
        self.assertEqual(reply["type"], "tfBook")
        self.assertEqual(reply["version"], 1)
        self.assertEqual(reply["state"], state, line[:72])
        self.assertIs(reply["ok"], state in {"idle", "receiving", "committed", "already_present", "aborted"})
        for field, expected in (("offset", offset), ("size", size)):
            self.assertIsInstance(reply[field], int)
            self.assertGreaterEqual(reply[field], 0)
            self.assertLessEqual(reply[field], 20 * 1024 * 1024)
            if expected is not None:
                self.assertEqual(reply[field], expected)
        return reply

    def set_flag(self, field, value):
        self.assertEqual(self.exchange(f"#set {field} {int(value)}"), {})

    def begin(self, name, data, state="receiving", *, offset=0, digest=None):
        return self.command(f"begin {name} {len(data)} {digest or checksum(data)}",
                            state, offset=offset, size=len(data) if state in ("receiving", "already_present") else None)

    def send(self, content):
        for offset in range(0, len(content), 1024):
            chunk = content[offset:offset + 1024]
            self.command(f"chunk {offset} {encoded(chunk)}", "receiving",
                         offset=offset + len(chunk), size=len(content))

    def metrics(self):
        return self.exchange("#metrics")

    def test_begin_validation_and_file_limits(self):
        digest = checksum(b"x")
        for name in ("../notes.txt", "a/b.txt", "a\\b.txt", "X:book.txt", ".hidden.txt",
                     "not-a-book.pdf", "book.txt.exe", "reader-font.bin", "a" * 93 + ".txt"):
            self.command(f"begin {name} 1 {digest}", "invalid")
        for size in ("0", "-1", "+1", "20971521", "9999999999999999999"):
            self.command(f"begin valid.txt {size} {digest}", "invalid")
        self.command("begin valid.txt 1 nope", "invalid")
        self.command(f"begin valid.txt 1 {digest} extra", "invalid")
        self.begin("a" * 92 + ".TXT", b"x")
        self.command("abort", "aborted", offset=0, size=0)
        self.command(f"begin max.epub {20 * 1024 * 1024} {digest}", "receiving")
        self.command("abort", "aborted")
        self.assertEqual(list(self.inbox.iterdir()), [])
        self.assertEqual(self.metrics()["scans"], 0)

    def test_offsets_encoding_resume_and_commit(self):
        name = "mixed.EpUb"
        content = bytes(range(256)) * 35 + b"last"
        self.assertEqual(self.command("status", "idle", offset=0, size=0)["ok"], True)
        self.begin(name, content)
        self.command("commit", "offset_mismatch", offset=0, size=len(content))
        self.command("chunk -1 YQ==", "invalid")
        self.command("chunk 0 @@@=", "invalid")
        self.command("chunk 0 " + encoded(b"x" * 1025), "invalid")
        self.command("chunk 1 YQ==", "offset_mismatch", offset=0)
        self.command("chunk 0 " + encoded(content[:1024]), "receiving", offset=1024)
        self.begin(name, content, offset=1024)
        self.command(f"begin other.txt 1 {checksum(b'x')}", "busy", offset=1024)
        self.command("chunk 0 YQ==", "offset_mismatch", offset=1024)
        self.assertEqual(self.metrics()["scans"], 0)
        self.assertFalse((self.inbox / name).exists())
        for offset in range(1024, len(content), 1024):
            chunk = content[offset:offset + 1024]
            self.command(f"chunk {offset} {encoded(chunk)}", "receiving", offset=offset + len(chunk))
        self.command("commit", "committed", offset=len(content), size=len(content))
        self.assertEqual((self.inbox / name).read_bytes(), content)
        self.assertFalse(self.pending.exists())
        metrics = self.metrics()
        self.assertEqual((metrics["publishes"], metrics["scans"]), (1, 1))
        self.assertGreater(metrics["reads"], 0)
        self.assertGreater(metrics["writes"], 0)
        self.begin(name, content, "already_present", offset=len(content))
        retried = self.metrics()
        self.assertEqual(retried["scans"], metrics["scans"] + 1)
        self.assertEqual(retried["publishes"], metrics["publishes"])
        self.assertEqual(retried["writes"], metrics["writes"])
        self.assertEqual((self.inbox / name).read_bytes(), content)

    def test_no_overwrite_even_if_existing_target_appears_at_commit(self):
        name = "already.txt"
        (self.inbox / name).write_bytes(b"other")
        self.begin(name, b"mine!", "conflict")
        self.assertEqual((self.inbox / name).read_bytes(), b"other")
        (self.inbox / "dir.txt").mkdir()
        self.begin("dir.txt", b"mine!", "conflict")
        self.begin("race.txt", b"mine!")
        self.send(b"mine!")
        self.set_flag("race", True)
        self.command("commit", "conflict")
        self.assertEqual((self.inbox / "race.txt").read_bytes(), b"racing owner")
        self.assertEqual(self.metrics()["scans"], 0)

    def test_hash_and_card_readback_detect_corruption(self):
        self.begin("wrong-digest.txt", b"mine!", digest=checksum(b"other"))
        self.send(b"mine!")
        self.command("commit", "hash_mismatch")
        self.assertFalse(self.pending.exists())
        self.begin("readback.txt", b"mine!")
        self.send(b"mine!")
        self.set_flag("corrupt_read", True)
        self.command("commit", "hash_mismatch")
        self.assertFalse(self.pending.exists())
        self.assertEqual(list(self.inbox.iterdir()), [])
        metrics = self.metrics()
        self.assertGreater(metrics["reads"], 0)
        self.assertEqual((metrics["scans"], metrics["publishes"]), (0, 0))

    def test_timeout_abort_and_previous_boot_fragment(self):
        self.pending.write_bytes(b"previous interrupted session")
        data = bytes(range(256)) * 40
        self.begin("t.txt", data)
        self.send(data)
        self.assertTrue(self.pending.exists())
        self.set_flag("advance", 60001)
        self.exchange("#tick")
        self.assertFalse(self.pending.exists())
        self.command("status", "idle", offset=0, size=0)
        self.command("commit", "inactive")
        self.begin("t.txt", data)
        self.send(data)
        self.command("abort", "aborted", offset=0, size=0)
        self.assertFalse(self.pending.exists())
        self.assertFalse((self.inbox / "t.txt").exists())
        self.assertEqual(self.metrics()["scans"], 0)

    def test_unexpected_directory_at_staging_path_is_preserved(self):
        self.pending.mkdir()
        protected = self.pending / "owner.txt"
        protected.write_bytes(b"keep existing directory")
        self.begin("blocked.txt", b"data", "io_error")
        self.assertTrue(self.pending.is_dir())
        self.assertEqual(protected.read_bytes(), b"keep existing directory")
        self.assertEqual(self.metrics()["scans"], 0)

    def test_guards_do_not_accept_writes_during_rec_or_without_a_card(self):
        data = b"content"
        for flag in ("record", "rec_pressed", "unsaved", "shutdown", "reconfiguring"):
            self.set_flag(flag, True)
            self.begin("blocked.txt", data, "busy")
            self.set_flag(flag, False)
        self.set_flag("mounted", False)
        self.begin("blocked.txt", data, "no_card")
        self.set_flag("mounted", True)
        self.set_flag("free", 1)
        self.begin("full.txt", data, "no_space")
        self.set_flag("free", 32 * 1024 * 1024)
        self.begin("record.txt", data)
        self.set_flag("record", True)
        self.command("chunk 0 " + encoded(data), "busy", offset=0)
        self.set_flag("record", False)
        self.send(data)
        self.set_flag("rec_pressed", True)
        self.command("commit", "busy")
        self.assertFalse((self.inbox / "record.txt").exists())
        self.set_flag("rec_pressed", False)
        self.command("commit", "committed")

    def test_first_file_waits_for_current_card_operation(self):
        data = b"begin during pagination"
        self.set_flag("locked", True)
        self.begin("waiting.txt", data)
        self.send(data)
        self.command("commit", "committed")
        self.assertEqual((self.inbox / "waiting.txt").read_bytes(), data)

    def test_write_failure_never_publishes_or_starts_scan(self):
        self.begin("failed.txt", b"mine!")
        self.send(b"mine!")
        self.set_flag("fail_write", True)
        self.command("commit", "io_error")
        self.assertFalse((self.inbox / "failed.txt").exists())
        self.assertEqual(self.metrics()["scans"], 0)

    def test_exact_pinned_font_uses_card_root(self):
        font = FONT.read_bytes()
        self.command(f"begin reader-font.bin {len(font)} {checksum(b'wrong')}", "invalid")
        self.begin("reader-font.bin", font)
        self.send(font)
        self.command("commit", "committed", offset=len(font), size=len(font))
        self.assertEqual((self.card / "reader-font.bin").read_bytes(), font)
        self.assertFalse((self.inbox / "reader-font.bin").exists())

    def test_system_font_installs_and_reverifies_without_a_card(self):
        font = SYSTEM_FONT.read_bytes()
        name = SYSTEM_FONT.name
        sha = checksum(font)
        self.set_flag("mounted", False)
        self.command(f"begin {name} {len(font)} {checksum(b'wrong')}", "invalid")
        self.command(f"begin {name} {len(font)-1} {sha}", "invalid")
        self.set_flag("internal_mounted", False)
        self.begin(name, font, "io_error")
        self.set_flag("internal_mounted", True)
        self.set_flag("internal_free", len(font))
        self.begin(name, font, "no_space")
        self.set_flag("internal_free", 4 * 1024 * 1024)
        self.pending.write_bytes(b"unrelated TF stage")
        self.system_pending.write_bytes(b"interrupted internal transfer")
        self.begin(name, font)
        self.send(font)
        self.command("commit", "committed", offset=len(font), size=len(font))
        self.assertEqual(self.system_font.read_bytes(), font)
        self.assertFalse(self.system_pending.exists())
        self.assertEqual(self.pending.read_bytes(), b"unrelated TF stage")
        self.assertEqual(list(self.inbox.iterdir()), [])
        first = self.metrics()
        self.assertGreater(first["reads"], 0)
        self.begin(name, font, "already_present", offset=len(font))
        second = self.metrics()
        self.assertEqual(second["writes"], first["writes"])
        self.assertEqual(second["publishes"], first["publishes"])
        self.assertEqual(second["scans"], first["scans"] + 1)

    def test_system_font_readback_and_conflicts_leave_old_data_intact(self):
        font = SYSTEM_FONT.read_bytes()
        name = SYSTEM_FONT.name
        self.set_flag("mounted", False)
        self.begin(name, font)
        self.send(font)
        self.set_flag("corrupt_read", True)
        self.command("commit", "hash_mismatch")
        self.assertFalse(self.system_font.exists())
        self.assertFalse(self.system_pending.exists())
        self.set_flag("corrupt_read", False)
        self.begin(name, font)
        self.send(font)
        original = bytes(len(font))
        self.system_font.write_bytes(original)
        self.command("commit", "conflict")
        self.assertEqual(self.system_font.read_bytes(), original)
        self.assertFalse(self.system_pending.exists())
        self.begin(name, font, "conflict")
        self.assertEqual(self.metrics()["publishes"], 0)

    @unittest.skipUnless(SHARP_FONT.is_file(), "native font asset unavailable")
    def test_native_pinned_font_publishes_separately(self):
        self.verify_native_publication("reader-font-24.bin",SHARP_FONT)

    @unittest.skipUnless(LARGE_FONT.is_file(), "large native font asset unavailable")
    def test_large_native_pinned_font_publishes_separately(self):
        self.verify_native_publication("reader-font-28.bin",LARGE_FONT)

    def verify_native_publication(self,name,path):
        font = path.read_bytes()
        sha = checksum(font)
        self.command(f"begin {name} {len(font)} {checksum(b'wrong')}", "invalid")
        self.command(f"begin {name} {len(font)-1} {sha}", "invalid")
        self.begin(name, font)
        self.send(font)
        self.command("commit", "committed", offset=len(font), size=len(font))
        self.assertEqual((self.card / name).read_bytes(), font)
        self.assertFalse((self.inbox / name).exists())
        self.command(f"begin {name} {len(font)} {sha}", "already_present",
                     offset=len(font), size=len(font))


if __name__ == "__main__":
    unittest.main(verbosity=2)

