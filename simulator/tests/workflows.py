"""End-to-end keyboard, persisted file, PIN and native module checks."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import unittest

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
from run import Client, scenario

BINARY = Path(sys.argv.pop(1)).resolve()
PANEL = sys.argv.pop(1) if len(sys.argv) > 1 and sys.argv[1] in ("ED078KC1", "ED060KD1") else "ED060KD1"
EXPECTED_SIZE = {"ED078KC1": (1872, 1404), "ED060KD1": (1448, 1072)}[PANEL]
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
        self.assertEqual(struct.unpack(">II", image[16:24]), EXPECTED_SIZE)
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
        self.assertEqual((self.root / "flash/note.md").read_text(), "One\nTw!o")
        self.client.close()
        self.start()
        self.page("Home")
        self.enter("filewiz")
        self.page("FileWiz")
        # apps/, journal/, note.md, sys/ sorted by name
        self.key("down", 2)
        self.key("enter")
        self.page("TXT")
        self.key("end")
        self.cmd("text", text="+")
        self.key("save")
        self.assertEqual((self.root / "flash/note.md").read_text(), "One\nTw!o+")

    def test_dialog_save_close_overwrite_and_cancel(self):
        old = self.root / "flash/note.md"
        old.write_bytes("\ufeff旧文稿".encode())
        self.enter("txt")
        self.cmd("text", text="会议𬺓")
        state = self.key("escape")
        self.assertEqual((state["actions"], state["focus"]),
                         (["Save & close", "Keep editing", "Discard"], 0))
        for word in ("s", "d", "YES"):
            self.cmd("text", text=word)
            self.cmd("serial", text=word)
        self.key("right")
        self.assertEqual(self.key("enter")["prompt"], "")
        self.cmd("text", text="。")
        self.key("escape")
        self.key("enter")
        self.cmd("text", text="note.md")  # replace the selected default name
        self.key("tab")
        self.assertEqual(self.key("enter")["actions"], ["Change name", "Replace"])
        self.assertEqual(self.key("escape")["prompt"], "Save document as")
        self.assertEqual(old.read_bytes(), "\ufeff旧文稿".encode())
        self.cmd("text", text="note.md")
        self.key("enter")
        self.key("right")
        self.assertEqual(self.key("enter")["page"], "Home")
        self.assertEqual(old.read_bytes(), "\ufeff会议𬺓。".encode())
        self.enter("/note.md")
        self.cmd("text", text="不保存")
        self.key("escape")
        self.key("left")
        self.assertEqual(self.key("enter")["page"], "Home")
        self.assertEqual(old.read_bytes(), "\ufeff会议𬺓。".encode())

    def test_filename_retry_and_save_during_composition(self):
        root = self.root / "flash"
        (root / "note.md").write_text("原文")
        self.enter("txt")
        self.cmd("serial", text="nihao")
        self.assertEqual(self.key("save")["prompt"], "Save document as")
        self.key("enter")
        self.assertEqual((root / "note-2.md").read_text(), "你好")
        self.cmd("serial", text="qqqqqqqqqq")
        self.key("save")
        self.assertEqual((root / "note-2.md").read_text(), "你好qqqqqqqqqq")
        self.key("escape")
        self.enter("txt")
        self.cmd("text", text="文件内容")
        self.key("escape")
        self.key("enter")
        self.key("backspace")
        self.assertIn("valid file name", self.key("enter")["message"])
        self.assertIn("valid file name", self.enter("坏?名")["message"])
        (root / "新稿.md.fold-new").mkdir()  # prevent writing the staging file
        state = self.enter("新稿")
        self.assertIn("Could not save", state["message"])
        self.assertEqual((state["page"], state["prompt"]), ("TXT", "Save document as"))
        self.cmd("serial", text="huiyijilu")
        self.key("tab")  # commit current candidate and focus Save
        self.assertEqual(self.key("enter")["page"], "Home")
        self.assertEqual((root / "会议记录.md").read_text(), "文件内容")
        self.assertEqual((root / "note.md").read_text(), "原文")

    def test_file_delete_safe_default_and_task_write_retry(self):
        path = self.root / "flash/01.md"
        path.write_text("文稿")
        self.enter("file")
        self.key("delete")
        self.assertEqual(self.cmd("state")["actions"], ["Cancel", "Delete"])
        self.key("enter")
        self.assertTrue(path.exists())
        self.key("delete")
        self.key("right")
        self.key("enter")
        self.assertFalse(path.exists())
        self.key("escape")
        self.enter("tasks")
        self.key("n")
        self.cmd("serial", text="nihao")
        self.key("tab", 3)
        block = self.root / "flash/sys/tasks.txt.fold-new"
        block.mkdir()
        state = self.key("enter")
        self.assertEqual((state["prompt"], state["message"]), ("Task name", "Could not save entry"))
        block.rmdir()
        self.key("tab", 3)
        self.key("enter")
        self.assertRegex((self.root / "flash/sys/tasks.txt").read_text(), r"^你好\|\d{8}\|0\|0\n$")

    def test_selection_composition(self):
        root = self.root / "flash"
        (root / "meeting.md").write_bytes("周三，周三".encode())
        self.enter("/meeting.md")
        self.key("shift-right", 2)
        self.cmd("serial", text="zhou")
        self.key("escape")
        self.key("save")
        self.assertEqual((root / "meeting.md").read_text(), "周三，周三")
        self.cmd("serial", text="zhouwu ")
        self.key("save")
        self.assertEqual((root / "meeting.md").read_text(), "周五，周三")
        self.key("undo")
        self.key("doc-home")
        self.key("mark")
        self.key("right", 2)
        self.cmd("text", text="周五")
        self.key("save")
        self.assertEqual((root / "meeting.md").read_text(), "周五，周三")
        self.key("select-all")
        self.cmd("serial", text="shi=")
        self.key("escape")  # preedit
        self.key("escape")  # selection
        self.page("TXT")
        self.key("escape")
        self.page("Home")

    def test_apps_and_pin(self):
        for command, page in [("file","FileWiz"),("settings","Settings"),
                              ("tasks","Tasks"),("cal","Calendar"),("journal","Journal"),("term","Terminal"),("app","App Loader")]:
            self.enter(command)
            self.page(page)
            self.snap(command+".png")
            self.key("escape")
            self.page("Home")
        self.enter("usb")
        self.page("Device info")
        self.key("escape")
        self.page("Settings")
        self.key("escape")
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
        self.key("right")
        self.key("enter")
        self.assertEqual(events.read_text(), "")
        self.key("escape")
        self.enter("journal")
        self.key("enter")
        self.cmd("text", text="Today")
        self.key("save")
        self.assertEqual((self.root / f"flash/journal/{today:%Y%m%d}.md").read_text(), "Today")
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
        note = self.root / "flash/note.md"
        self.assertEqual(note.read_text(), "Recovered")
        note.rename(note.with_name("note.md.fold-old"))
        self.enter("/note.md")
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

    def test_initials_and_full_pinyin(self):
        self.enter("txt")
        singles = self.key("h")["candidates"]
        self.assertEqual(len(singles), 5)
        self.assertTrue(all(len(word) == 1 for word in singles))
        self.assertIn("好", singles)
        self.key(str(singles.index("好") + 1))
        for code in ("h'h", "hh"):
            self.assertEqual(self.cmd("serial", text=code)["candidates"][1], "很好")
            if code == "hh":
                self.key("2")
            else:
                self.key("escape")
        self.assertEqual(self.cmd("serial", text="henhao")["candidates"][0], "很好")
        self.key("space")
        self.key("save")
        self.key("enter")
        self.assertEqual((self.root / "flash/note.md").read_text(), "好很好很好")
        self.client.close()
        self.start()
        self.enter("txt")
        self.assertEqual(self.cmd("serial", text="hh")["candidates"][0], "很好")

    def test_mixed_spelling_on_keyboard_and_serial(self):
        self.enter("term")
        self.cmd("serial", text="edit /\x07zenmy \x07.md\r")
        self.page("TXT")
        doc = self.root / "flash/怎么样.md"
        expected = ""
        for code in ("zenmy", "zenmey", "zmeyang", "zmyang", "zenmya", "zen'm'y", "zenmeyagn"):
            for source in ("keyboard", "serial"):
                with self.subTest(code=code, source=source):
                    if source == "keyboard":
                        for c in code:
                            page = self.key(c)
                    else:
                        page = self.cmd("serial_bytes", bytes=list(code.encode()))
                    self.assertEqual(page["candidates"][0], "怎么样")
                    self.key("space")
                    expected += "怎么样"
        for code in ("zenmeyaang", "zenmeyangg"):
            page = self.cmd("serial", text=code)["candidates"]
            self.assertIn("怎么样", page)
            self.key("escape")
        self.cmd("serial", text="zenmeyagx\x7fn ")
        self.cmd("serial", text="zenmy\x1b")
        self.cmd("serial", text="zenmy\r")
        self.cmd("serial", text="\x07zenmy\x07")
        expected += "怎么样zenmyzenmy"
        self.key("save")
        self.assertEqual(doc.read_bytes(), expected.encode())
        self.key("escape")
        self.enter("/怎么样.md")
        self.key("end")
        self.cmd("serial", text="xi'an ")
        self.key("save")
        self.assertEqual(doc.read_bytes(), (expected + "西安").encode())

    def test_visible_candidate_keys_match_saved_text(self):
        self.enter("term")
        self.cmd("serial", text="edit /choices.md\r")
        content = ""
        for code in ("hh", "shi=", "zhonghuarenmingongheguo"):
            for index, key in enumerate(("1", "2", "3", "4", "5", "space")):
                page = self.cmd("serial", text=code)["candidates"]
                self.assertEqual(len(page), 5)
                content += page[index % 5]
                self.key(key)
                self.key("save")
                self.assertEqual((self.root / "flash/choices.md").read_text(), content)

    def test_mixed_learning_paging_and_length(self):
        self.enter("txt")
        for attempt in range(2):
            page = self.cmd("serial", text="zenmeya")["candidates"]
            self.assertEqual(page[:2], ["怎么呀", "怎么样"])
            self.key("2")
        self.assertEqual(self.cmd("serial", text="zenmeya")["candidates"][0], "怎么样")
        self.key("escape")
        self.assertEqual(self.cmd("serial", text="zenmeyan")["candidates"][0], "怎么眼")
        self.key("escape")
        page = self.cmd("serial", text="hh=")["candidates"]
        self.key("escape")
        self.cmd("serial", text="hh=2")
        self.cmd("serial", text="z" * 50)
        self.assertEqual(self.cmd("state")["preedit"], "z" * 48)
        self.key("escape")
        self.key("save")
        self.key("enter")
        self.assertEqual((self.root / "flash/note.md").read_text(), "怎么样怎么样" + page[1])
        self.cmd("advance", ms=1000)
        freq = self.root / "flash/sys/ime-frequency.tsv"
        deadline = time.monotonic() + 3
        while (not freq.exists() or "zenmeya\t怎么样\t2" not in freq.read_text()) and time.monotonic() < deadline:
            self.cmd("state")
            time.sleep(.01)
        self.assertIn("zenmeya\t怎么样\t2", freq.read_text())
        self.client.close()
        self.start()
        self.enter("txt")
        self.assertEqual(self.cmd("serial", text="zenmeya")["candidates"][0], "怎么样")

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
        self.assertEqual((self.root / "flash/note.md").read_text(), chosen)
        self.key("escape")
        self.enter("settings")
        self.key("end")
        self.assertEqual(self.key("enter")["locale"], "en")
        self.client.close()
        self.start()
        self.assertEqual(self.cmd("state")["locale"], "en")
        self.enter("txt")
        self.assertEqual(self.cmd("serial", text="shi")["candidates"][0], chosen)

    def test_learning_retry_during_repeated_commits(self):
        self.enter("txt")
        path = self.root / "flash/sys/ime-frequency.tsv"
        blocker = path.with_name(path.name + ".fold-old")
        blocker.mkdir()
        self.cmd("serial", text="shi=")
        chosen = self.cmd("state")["candidates"][1]
        self.key("2")
        self.assertFalse(path.exists())
        self.cmd("advance", ms=800)  # Start a write that cannot recover its path.
        time.sleep(.03)
        self.cmd("state")
        self.assertFalse(path.exists())
        blocker.rmdir()
        # Continue learning faster than the idle threshold for over five seconds.
        for _ in range(24):
            self.cmd("serial", text="nihao ")
            self.cmd("advance", ms=250)
        deadline = time.monotonic() + 2
        while not path.exists() and time.monotonic() < deadline:
            self.cmd("state")
            time.sleep(.005)
        self.assertIn(f"shi\t{chosen}\t1", path.read_text())
        self.cmd("advance", ms=1000)
        while "nihao\t你好\t24" not in path.read_text() and time.monotonic() < deadline:
            self.cmd("state")
            time.sleep(.005)
        self.assertIn("nihao\t你好\t24", path.read_text())
        self.cmd("serial", text="xi'an ")
        self.key("save")
        self.key("enter")
        # Abrupt process termination bypasses the normal shutdown flush.
        proc = self.client.process
        proc.kill()
        proc.wait(timeout=2)
        proc.stdin.close()
        proc.stdout.close()
        self.start()
        self.assertEqual((self.root / "flash/note.md").read_text(), chosen + "你好"*24 + "西安")
        self.enter("txt")
        self.assertEqual(self.cmd("serial", text="shi")["candidates"][0], chosen)

    def test_bom_invalid_and_wrap(self):
        directory = self.root / "flash"
        note = directory / "原文.txt"
        # Fill the first row, then wrap immediately before the supplementary glyph.
        line = "汉" * ((EXPECTED_SIZE[0] - 72) // 48)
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
        self.key("backspace", len("/note.md"))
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
        self.cmd("serial", text="zenmeyagn ")
        self.key("save")
        self.assertEqual(note.read_text(), "你好，𬺓怎么样")

    def test_task_form_and_command_focus(self):
        self.enter("tasks")
        self.key("n")
        self.assertEqual(self.cmd("serial", text="zenmy")["candidates"][0], "怎么样")
        self.key("space")
        self.assertIn("Due", self.key("tab")["prompt"])
        self.assertIn("Priority", self.key("down")["prompt"])
        self.key("backspace")
        self.key("4")
        self.assertEqual(self.key("tab")["focus"], 0)
        self.key("enter")
        data = self.root / "flash/sys/tasks.txt"
        self.assertRegex(data.read_text(), r"^怎么样\|\d{8}\|4\|0\n$")
        self.client.close()
        self.start()
        self.enter("tasks")
        self.key("enter")
        self.key("save")
        self.assertEqual(len(data.read_text().splitlines()), 1)
        self.key("esc")
        self.enter("term")
        self.assertFalse(self.cmd("state")["ime"])
        self.cmd("serial", text="edit /\x07huiyijilu \x07.md\r")
        self.page("TXT")
        self.assertTrue(self.cmd("state")["ime"])
        self.cmd("serial", text="chongqing \x13")
        self.assertEqual((self.root / "flash/会议记录.md").read_text(), "重庆")

    def test_enter_after_heading_starts_plain_paragraph(self):
        self.enter("txt")
        self.cmd("text", text="# 会议记录")
        self.key("enter")
        self.cmd("text", text="## 下一章")
        self.key("enter")
        self.cmd("text", text="正文")
        self.cmd("serial", text="\r1. nihao \r\r")
        self.key("ime")
        self.cmd("serial", text="https://fold.test/ | `md`")
        self.key("ime")
        self.cmd("serial", text="chongqing ")
        self.key("save")
        self.key("enter")
        self.assertEqual((self.root / "flash/note.md").read_text(), "# 会议记录\n## 下一章\n正文\n1. 你好\nhttps://fold.test/ | `md`重庆")

    def test_markdown_editing_and_outline(self):
        file = self.root / "flash/写作.md"
        original = "\ufeff# 标题\r\n## 第二章\r\n- [ ] 会议\r\n"
        literal = "```text\r\n# 原样\r\n```\r\n| 列 |\r\n| :-- |\r\n"
        file.write_bytes((original + literal).encode())
        self.enter("/写作.md")
        self.assertEqual(self.cmd("state")["text_scale"], 2)
        self.key("size")
        self.assertEqual(self.cmd("state")["text_scale"], 3)
        self.key("outline")
        self.key("end")
        self.key("enter")
        self.key("home")
        self.key("end")
        self.cmd("text", text=" 笔记")
        self.key("find")
        self.enter("会议")
        self.key("check")
        self.key("undo")
        self.key("redo")
        self.key("end")
        self.cmd("serial", text="\rnihao \x13")
        expected = original.replace("第二章","第二章 笔记").replace("- [ ] 会议","- [x] 会议\r\n- [ ] 你好")+literal
        self.assertEqual(file.read_bytes(), expected.encode())
        self.key("esc")
        self.client.close()
        self.start()
        self.enter("/写作.md")
        self.assertEqual(self.cmd("state")["text_scale"], 3)
        self.cmd("text",text="𬺓")
        self.key("save")
        self.assertEqual(file.read_bytes(),expected.replace("你好","你好𬺓").encode())

    def test_old_journal_and_large_notes(self):
        from datetime import datetime, timezone
        day = datetime.now(timezone.utc).strftime("%Y%m%d")
        old = self.root / f"flash/journal/{day}.txt"
        old.write_bytes("旧日记".encode())
        self.enter("journal")
        self.key("enter")
        self.key("end")
        self.cmd("text", text="。")
        self.key("save")
        self.assertEqual(old.read_text(), "旧日记。")
        self.assertFalse(old.with_suffix(".md").exists())
        self.key("esc")
        large = self.root / "flash/大.md"
        head = "# 目录\n"
        line = "一段文字。\n"
        body = head + line*((1024*1024-32)//len(line.encode())) + "# 尾章"
        large.write_text(body)
        self.enter("/大.md")
        self.key("outline")
        self.key("end")
        self.key("enter")
        self.key("end")
        self.cmd("text",text="𬺓")
        self.assertIn("full",self.cmd("text",text="全文"*20)["message"])
        self.key("save")
        self.assertEqual(large.read_text(),body+"𬺓")

    def test_wifi_state_machine(self):
        self.enter("wifi")
        self.page("Wi-Fi")
        self.key("down")  # Fold Lab (protected)
        self.key("enter",2)
        self.assertEqual(self.cmd("state")["prompt"],"Network password")
        self.enter("wrong!2468")
        self.assertEqual(self.cmd("state")["wifi_status"],"Incorrect password")
        self.key("down")
        self.key("enter",2)
        self.enter("Fold-Test-2468")
        self.assertEqual(self.cmd("state")["wifi_ip"],"192.0.2.12")
        self.cmd("wifi_drop")
        self.assertEqual(self.cmd("state")["wifi_status"],"Disconnected")
        self.key("esc",2)
        self.enter("txt")
        self.cmd("serial",text="nihao ")
        self.cmd("advance",ms=10100)
        self.assertEqual(self.cmd("state")["wifi_status"],"Connected")
        self.key("save")
        self.key("enter")
        self.assertEqual((self.root/"flash/note.md").read_text(),"你好")
        self.client.close()
        self.start()
        self.assertEqual(self.cmd("state")["wifi_status"],"Connected")
        self.enter("wifi")
        self.key("down")
        self.key("enter")
        self.key("down")
        self.key("enter")
        self.enter("not-correct")
        self.assertEqual(self.cmd("state")["wifi_status"],"Incorrect password")
        self.client.close()
        self.start()
        self.assertEqual(self.cmd("state")["wifi_status"],"Connected")
        self.enter("wifi")
        self.key("down")
        self.key("enter")
        self.key("end")
        self.key("enter")
        self.assertEqual(self.cmd("state")["actions"], ["Cancel", "Forget network"])
        self.key("right")
        self.key("enter") # forget
        self.assertEqual(self.cmd("state")["wifi_status"],"Offline")
        self.key("end")
        self.key("enter",2) # DHCP does not finish
        self.cmd("advance",ms=21000)
        self.assertEqual(self.cmd("state")["wifi_status"],"Connection timed out")
        self.key("end")
        self.key("enter",2)
        self.key("enter") # cancel
        self.assertEqual(self.cmd("state")["wifi_status"],"Offline")
        self.client.close()
        self.start()
        self.assertEqual(self.cmd("state")["wifi_status"],"Offline")

    def test_wifi_empty_scan_and_open_network(self):
        from unittest.mock import patch
        self.client.close()
        with patch.dict("os.environ", {"FOLD_SIM_EMPTY_SCAN": "1"}):
            self.start()
        self.enter("wifi")
        self.assertEqual(self.key("end")["selected"], 0)
        self.client.close()
        self.start()
        self.enter("wifi")
        self.key("down", 2)  # 访客网络
        self.key("enter", 2)
        self.assertEqual(self.cmd("state")["wifi_status"], "Connected")
        self.assertEqual(self.cmd("state")["prompt"], "")

    def test_visible_page_navigation(self):
        from datetime import datetime, timezone
        date=datetime.now(timezone.utc).strftime("%Y%m%d")
        events=self.root/"flash/sys/events.txt"
        events.write_text("".join(f"事件 {i}|{date}|09:00|60|NO|\n" for i in range(24)))
        self.enter("cal")
        self.assertEqual(self.key("pagedown")["selected"], (EXPECTED_SIZE[1] - 110 - 660) // 80)
        self.assertEqual(self.key("pageup")["selected"],0)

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
        for name, manifest, message in [("old.tar","name=Old\n","Incompatible"),("device.tar","name=Other\nabi=5\n","missing")]:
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
