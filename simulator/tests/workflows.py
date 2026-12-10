"""End-to-end keyboard, persisted file, PIN and native module checks."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
from run import Client, scenario

BINARY = Path(sys.argv.pop(1)).resolve()
SDK = HERE.parent / "Code/PocketMageOS/lib/PocketMage_SDK/fold"


class Workflow(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.start()
        self.addCleanup(lambda: self.client.close())
        self.assertEqual(self.cmd("state")["page"], "Welcome")
        self.key("enter", 3)
        self.page("Home")

    def start(self):
        self.client = Client(BINARY, self.root, self.root / "results")

    def cmd(self, op, **fields):
        return self.client.command(dict(op=op, **fields))

    def key(self, key, times=1):
        for _ in range(times):
            state = self.cmd("key", key=key)
        return state

    def page(self, expected):
        self.assertEqual(self.cmd("state")["page"], expected)

    def enter(self, text):
        self.cmd("text", text=text)
        return self.key("enter")

    def snap(self, name):
        self.cmd("screenshot", path=name)
        image = (self.root / "results" / name).read_bytes()
        self.assertEqual(struct.unpack(">II", image[16:24]), (1448, 1072))
        return image

    def test_storage_and_input(self):
        self.enter("txt")
        self.page("TXT")
        self.key("ime")
        first = self.snap("empty.png")
        self.cmd("serial", text="One\r")
        self.cmd("serial", text="\nTwo.\x7f")
        self.cmd("serial", text="\x1b[")
        self.cmd("serial", text="D!")
        self.key("refresh")
        self.assertNotEqual(first, self.snap("typed.png"))
        self.key("save")
        self.key("enter")
        self.key("escape")
        self.assertEqual((self.root / "flash/note.txt").read_text(), "One\nTw!o")
        self.client.close()
        self.start()
        self.page("Home")
        self.enter("filewiz")
        self.page("FileWiz")
        # apps/, journal/, note.txt, sys/ sorted by name
        self.key("down", 2)
        self.key("enter")
        self.page("TXT")
        self.key("end")
        self.cmd("text", text="+")
        self.key("save")
        self.assertEqual((self.root / "flash/note.txt").read_text(), "One+\nTw!o")

    def test_apps_and_pin(self):
        for command, page in [("file","FileWiz"),("usb","USB Transfer"),("chat","COMM"),("settings","Settings"),
                              ("tasks","Tasks"),("cal","Calendar"),("journal","Journal"),("term","Terminal"),("app","App Loader")]:
            self.enter(command)
            self.page(page)
            self.snap(command+".png")
            self.key("escape")
            self.page("Home")
        self.enter("dict")
        self.enter("apple")
        self.page("Lexicon")
        self.key("escape")
        self.enter("lock on")
        self.enter("1357")
        self.enter("1357")
        self.key("escape")
        self.enter("lock")
        self.page("Locked")
        self.key("escape")
        self.page("Locked")
        self.enter("9999")
        self.page("Locked")
        self.client.close()
        self.start()
        self.page("Locked")
        self.enter("1357")
        self.page("Home")

    def test_lists_and_interpreter(self):
        tasks = self.root / "flash/sys/tasks.txt"
        tasks.write_text("".join(f"Task {i:02}|2026-12-30|1|0\n" for i in range(35)))
        self.enter("tasks")
        a = self.snap("first.png")
        self.key("pagedown")
        self.assertNotEqual(a, self.snap("next.png"))
        self.key("end")
        self.key("space")
        self.assertTrue(tasks.read_text().endswith("Task 34|2026-12-30|1|1\n"))
        self.key("escape")
        self.enter("term")
        self.enter('brew writeFile("/test.txt","hello"); print(getTouch());')
        self.assertEqual((self.root/"flash/test.txt").read_text(), "hello")

    def test_organizer_and_scripting(self):
        from datetime import datetime, timezone
        today = datetime.now(timezone.utc).date()
        self.enter("tasks")
        self.key("n")
        self.enter("Pack reader")
        self.key("enter", 2)
        tasks = self.root / "flash/sys/tasks.txt"
        self.assertEqual(tasks.read_text(), f"Pack reader|{today:%Y%m%d}|0|0\n")
        self.key("space")
        self.assertTrue(tasks.read_text().endswith("|1\n"))
        self.key("escape")
        self.enter("cal")
        self.key("n")
        self.enter("Standup")
        self.key("enter", 3)
        self.key("backspace", 2)
        self.enter("DAILY")
        self.enter("Bring notebook")
        events = self.root / "flash/sys/events.txt"
        self.assertTrue(events.read_text().endswith("|09:00|60|DAILY|Bring notebook\n"))
        self.key("right")
        self.key("delete")
        self.assertIn("Delete", self.cmd("state")["prompt"])
        self.enter("YES")
        self.assertEqual(events.read_text(), "")
        self.key("escape")
        self.enter("journal")
        self.key("enter")
        self.cmd("text", text="Today")
        self.key("save")
        self.assertEqual((self.root / f"flash/journal/{today:%Y%m%d}.txt").read_text(), "Today")
        self.key("escape")
        self.enter("term")
        blank = self.snap("term.png")
        self.enter('brew inkBackground(0); inkRect(0,0,180,180,0,0); updateInk();')
        self.assertNotEqual(blank, self.snap("drawing.png"))
        self.key("escape")
        self.page("Terminal")

    def test_scenario_restart_and_recovery(self):
        self.client.close()
        actions = [{"op": "assert", "path": "page", "equals": "Home"},
                   {"op": "serial", "text": "txt\r\n\u0007Recovered\u0013\r"},
                   {"op": "restart"}, {"op": "wait", "path": "page", "equals": "Home"}]
        scenario_file = self.root / "scenario.json"
        scenario_file.write_text(json.dumps(actions))
        try:
            scenario(BINARY, self.root, self.root / "results", scenario_file)
        finally:
            self.start()
        note = self.root / "flash/note.txt"
        self.assertEqual(note.read_text(), "Recovered")
        note.rename(note.with_name("note.txt.fold-old"))
        self.enter("/note.txt")
        self.page("TXT")
        self.assertEqual(note.read_text(), "Recovered")
        self.key("escape")
        # A protected existing document must survive an unsuccessful editor open.
        large = self.root / "flash/large.txt"
        large.write_bytes(b"x" * (1024 * 1024 + 1))
        self.enter("term")
        self.enter("edit /large.txt")
        self.page("Terminal")
        self.assertEqual(large.stat().st_size, 1024 * 1024 + 1)

    def test_chinese_document(self):
        self.assertEqual(self.cmd("state")["locale"], "zh-CN")
        self.enter("file")
        self.key("n")
        self.assertEqual(
            self.cmd("serial", text="huiyijilu")["candidates"][0], "会议记录"
        )
        self.key("space")
        # Edit a filename at a codepoint boundary, then type its ASCII extension.
        self.key("left")
        self.key("delete")
        self.cmd("text", text="录.txt")
        self.key("enter")
        self.page("TXT")
        note = self.root / "flash/会议记录.txt"
        for code, word in [
            ("nihao", "你好"),
            ("chongqing", "重庆"),
            ("xi'an", "西安"),
            ("zhongyao", "重要"),
            ("nihaochongqing", "你好重庆"),
        ]:
            self.assertEqual(self.cmd("serial", text=code)["candidates"][0], word)
            self.key("space")
        self.cmd("serial", text=",")
        self.key("enter")
        self.cmd("serial", text="niha")
        self.key("backspace")
        self.assertEqual(self.cmd("state")["preedit"], "nih")
        self.key("escape")
        self.cmd("serial", text="fold\r")  # raw spelling
        self.cmd("serial", text="\x07 ABC")
        for byte in "𬺓".encode():
            self.cmd("serial_bytes", bytes=[byte])
            self.cmd("advance", ms=100)
        self.cmd("text", text="旧。")
        self.key("left")
        self.key("backspace")
        self.key("save")
        expected = "你好重庆西安重要你好重庆，\nfold ABC𬺓。"
        self.assertEqual(note.read_bytes(), expected.encode())
        self.key("escape")
        self.enter("/会议记录.txt")
        self.key("down")
        self.key("end")
        self.key("left")
        self.key("left")
        self.key("delete")
        self.key("save")
        self.assertEqual(note.read_text(), expected.replace("𬺓", ""))

    def test_ime_learning_and_language(self):
        self.enter("txt")
        first = self.cmd("serial", text="shi")["candidates"]
        self.assertEqual(len(first), 5)
        page = self.key("=")
        self.assertEqual(page["candidate_offset"], 5)
        chosen = page["candidates"][1]
        self.assertEqual(self.key("-")["candidates"], first)
        self.key("=")
        self.key("2")
        self.key("save")
        self.key("enter")
        self.assertEqual((self.root / "flash/note.txt").read_text(), chosen)
        self.key("escape")
        self.enter("settings")
        self.key("end")
        self.assertEqual(self.key("enter")["locale"], "en")
        self.client.close()
        self.start()
        self.assertEqual(self.cmd("state")["locale"], "en")
        self.enter("txt")
        self.assertEqual(self.cmd("serial", text="shi")["candidates"][0], chosen)

    def test_bom_invalid_and_wrap(self):
        directory = self.root / "flash"
        note = directory / "原文.txt"
        # Width is 1336 pixels, i.e. 55 full-width glyphs on the first visual line.
        line = "汉" * 55
        note.write_bytes(("\ufeff" + line + "𬺓文\n中").encode())
        self.enter("/原文.txt")
        self.key("down")
        self.key("right")
        self.key("backspace")
        self.cmd("text", text="好")
        self.key("up")
        self.key("delete")
        self.key("save")
        self.assertEqual(
            note.read_bytes(), ("\ufeff" + line[:-1] + "好文\n中").encode()
        )
        self.key("escape")
        bad = directory / "损坏.txt"
        bad.write_bytes(b"\xe4\xb8\xad\xff")
        state = self.enter("/损坏.txt")
        self.assertIn("UTF-8", state["message"])
        self.page("Home")
        self.enter("txt")
        self.cmd("text", text="替换")
        self.key("save")
        self.key("backspace", len("/note.txt"))
        self.enter("损坏.txt")
        self.assertIn("UTF-8", self.cmd("state")["message"])
        self.assertEqual(bad.read_bytes(), b"\xe4\xb8\xad\xff")

    def test_windows_newlines_and_external_change(self):
        note = self.root / "flash/换行.txt"
        note.write_bytes("甲\r\n𬺓".encode())
        self.enter("/换行.txt")
        self.key("end")
        self.key("right")
        self.key("backspace")
        self.key("enter")
        self.key("save")
        self.assertEqual(note.read_bytes(), "甲\r\n𬺓".encode())
        note.write_bytes(b"\xff")
        self.cmd("text", text="乙")
        self.assertIn("UTF-8", self.key("save")["message"])
        self.assertEqual(note.read_bytes(), b"\xff")

    def test_chinese_module(self):
        package = self.root / "flash/apps/note.tar"
        subprocess.run(
            [
                sys.executable,
                SDK / "build_app.py",
                SDK / "examples/chinese_note",
                "--target",
                "desktop",
                "--output",
                package,
            ],
            check=True,
        )
        self.enter("loader")
        self.key("enter")
        self.key("down")
        self.key("enter", 2)
        self.key("escape")
        self.enter("a")
        self.page("Application")
        self.cmd("serial", text="nihao ")
        self.cmd("text", text="，𬺓文")
        self.key("backspace")
        self.key("save")
        note = self.root / "flash/应用便笺.txt"
        self.assertEqual(note.read_text(), "你好，𬺓")
        self.key("escape")
        self.enter("a")
        self.cmd("serial", text="chongqing ")
        self.key("save")
        self.assertEqual(note.read_text(), "你好，𬺓重庆")

    def test_module(self):
        package = self.root / "flash/apps/hello.tar"
        subprocess.run([sys.executable, SDK/"build_app.py", SDK/"examples/hello", "--target", "desktop", "--output", package], check=True)
        self.enter("loader")
        self.key("enter")  # choose A
        self.key("down")
        self.key("enter")  # install
        self.assertIn("Installed", self.key("enter")["message"])
        self.key("escape")
        for _ in range(2):
            self.enter("a")
            self.page("Application")
            self.key("ime")
            self.page("Application")
            self.snap("module.png")
            self.key("space")
            self.page("Home")
        for name, manifest, message in [("old.tar","name=Old\n","Incompatible"),("device.tar","name=Other\nabi=3\n","missing")]:
            properties=self.root/"app.properties"
            properties.write_text(manifest)
            with tarfile.open(package,"w") as tar:
                tar.add(properties,"app.properties")
            self.enter("loader")
            self.key("enter")
            self.key("down")
            self.key("enter")
            self.assertIn(message,self.key("enter")["message"])
            self.key("escape")
            self.enter("a")
            self.page("Application")
            self.key("escape")


if __name__ == "__main__":
    unittest.main()
