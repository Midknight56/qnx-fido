# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Check the audit page: the lock state, the table rows and the wording the film check reads."""
import hashlib
import importlib.util
import re
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
KEY = hashlib.sha256(b"unit key").hexdigest()
EVENTS = (
    ("none", "clock_write", "refused_locked"),
    (KEY, "verification", "allowed"),
    (KEY, "session", "opened"),
    (KEY, "clock_write", "allowed"),
    (KEY, "session", "expired"),
    (KEY, "clock_write", "refused_expired"),
    ("none", "verification", "refused"),
)
# The film check counts these words in the page. The lock panel must not add any.
RESULT_WORDS = re.compile(r"\b(?:refused|allowed|opened|expired)\b")


def load(path=HERE / "render.py"):
    spec = importlib.util.spec_from_file_location("audit_render", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def page(module, count):
    with tempfile.TemporaryDirectory() as folder:
        log = Path(folder) / "audit.tsv"
        log.write_text("".join(f"2026-12-03T10:00:{i:02d}Z\t{k}\t{a}\t{r}\n"
                               for i, (k, a, r) in enumerate(EVENTS[:count])), encoding="ascii")
        return module.render(log)


class AuditPage(unittest.TestCase):
    def setUp(self):
        self.module = load()

    def test_locked_before_any_session(self):
        text = page(self.module, 1)
        self.assertIn('<p class="state">LOCKED</p>', text)
        self.assertIn('<section class="lock" ', text)

    def test_unlocked_only_while_the_session_is_open(self):
        self.assertIn('<p class="state">UNLOCKED</p>', page(self.module, 3))
        self.assertIn('<p class="state">UNLOCKED</p>', page(self.module, 4))
        self.assertIn('<p class="state">LOCKED</p>', page(self.module, 5))

    def test_counts_come_from_the_rows(self):
        text = page(self.module, 7)
        self.assertIn("<dt>Key checks passed</dt><dd class=\"good\">1</dd>", text)
        self.assertIn("<dt>Key checks failed</dt><dd class=\"bad\">1</dd>", text)
        self.assertIn("<dt>Records</dt><dd>7</dd>", text)

    def test_table_keeps_every_row_and_value(self):
        text = page(self.module, 7)
        body = text.split("<tbody>", 1)[1].split("</tbody>", 1)[0]
        self.assertEqual(body.count("<tr "), 7)
        for key, action, result in EVENTS:
            self.assertIn(f"<td>{key}</td><td>{action}</td><td>{result}</td>", body)

    def test_lock_panel_adds_no_result_words(self):
        text = page(self.module, 7)
        panel = text.split('<section class="lock', 1)[1].split("</section>", 1)[0]
        self.assertEqual(RESULT_WORDS.findall(re.sub(r"<[^>]+>", " ", panel).lower()), [])

    def test_failed_rows_are_marked(self):
        body = page(self.module, 7).split("<tbody>", 1)[1]
        self.assertEqual(body.count('<tr class="bad">'), 3)
        self.assertEqual(body.count('<tr class="ok">'), 4)


if __name__ == "__main__":
    unittest.main()
