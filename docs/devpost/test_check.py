# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Word rule and tagline count of the draft check."""

import unittest

import check


class WordRule(unittest.TestCase):
    def test_plain_words_are_allowed(self):
        for text in ("Innovation & AI Creativity", "No AI is used.", "a threat model", "the user agent"):
            self.assertIsNone(check.BANNED.search(text), text)

    def test_vendor_names_are_banned(self):
        for name in ("Cl" "aude", "Co" "dex", "Gem" "ini", "Chat" "G" "PT", "Open" "AI", "Anthrop" "ic", "Cop" "ilot"):
            self.assertIsNotNone(check.BANNED.search(f"Written with {name}."), name)

    def test_team_roles_are_banned(self):
        for word in ("wor" "ker", "wor" "kers", "la" "ne", "la" "nes", "le" "ad", "le" "ads"):
            self.assertIsNotNone(check.BANNED.search(f"the {word} ran it"), word)

    def test_longer_words_are_not_caught(self):
        for text in ("a leader board", "plane", "leading zeros", "solid"):
            self.assertIsNone(check.BANNED.search(text), text)


class Tagline(unittest.TestCase):
    def test_link_is_not_counted(self):
        line = "One line of text. [Build](../../BUILD.md)"
        self.assertEqual(len(check.TAGLINE_LINK.sub("", line)), len("One line of text."))


class Draft(unittest.TestCase):
    def test_draft_passes(self):
        self.assertEqual(check.check((check.HERE / "DRAFT.md").read_text(encoding="utf-8")), [])


if __name__ == "__main__":
    unittest.main()
