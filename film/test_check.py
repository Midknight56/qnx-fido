# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
import json
from pathlib import Path
import tempfile
import unittest

from PIL import Image, ImageDraw, ImageFont

from check import (
    CAPTIONS, CLIPS, extract_frame, frame_data, ocr, require_clear, source,
    verify_audit, verify_captions, verify_media,
)


class CheckFilm(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory()
        self.addCleanup(self.work.cleanup)
        self.root = Path(self.work.name)
        self.raw = self.root / "raw"
        self.frames = self.raw / "page"
        self.frames.mkdir(parents=True)
        self.cast = self.raw / "console.cast"
        self.cast.write_text('{"version":2,"width":80,"height":24}\n'
                             '[0.1,"o","QNX ready"]\n', encoding="utf-8")
        (self.frames / "0.png").touch()
        (self.frames / "frames.json").write_text('[[0, "0.png"]]\n', encoding="utf-8")
        self.manifest = self.root / (CLIPS[0] + ".source.json")
        self.record = {"cast": "raw/console.cast", "frames": "raw/page",
                       "start": 0, "duration": 10, "cast_origin": 0}

    def save(self):
        self.manifest.write_text(json.dumps(self.record), encoding="utf-8")

    def test_live_clip_requires_both_sources(self):
        with self.assertRaisesRegex(ValueError, "source manifest"):
            source(self.root, CLIPS[0])
        self.assertIsNone(source(self.root, CLIPS[5]))
        self.save()
        self.assertEqual(source(self.root, CLIPS[0])[0], self.cast)
        self.record["frames"] = "raw/missing"
        self.save()
        with self.assertRaisesRegex(ValueError, "frame folder"):
            source(self.root, CLIPS[0])

    def test_cast_rejects_a_split_visible_word(self):
        self.cast.write_text('{"version":2,"width":80,"height":24}\n'
                             '[0.1,"o","Qe"]\n[0.2,"o","MU"]\n', encoding="utf-8")
        self.save()
        with self.assertRaisesRegex(ValueError, "blocked word"):
            source(self.root, CLIPS[0])

    def test_cast_checks_an_erased_line(self):
        header = '{"version":2,"width":80,"height":24}'
        event = json.dumps([0.1, "o", "QEMU\x1b[2J\x1b[HQNX ready"])
        self.cast.write_text(f"{header}\n{event}\n", encoding="utf-8")
        self.save()
        with self.assertRaisesRegex(ValueError, "blocked word"):
            source(self.root, CLIPS[0])

    def test_frame_text_rejects_blocked_words(self):
        require_clear("Keygate clock_write refused_expired", "frame")
        for phrase in ("LibFido2", "Software Key", "T7", "(test)", "emulated"):
            with self.subTest(phrase=phrase), self.assertRaisesRegex(ValueError, "blocked word"):
                require_clear(phrase, "frame")
        image = Image.new("RGB", (800, 160), "white")
        font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 48)
        ImageDraw.Draw(image).text((30, 40), "Software key", font=font, fill="black")
        frame = self.frames / "0.png"
        image.save(frame)
        with self.assertRaisesRegex(ValueError, "blocked word"):
            require_clear(ocr(frame), "frame")

    def test_media_formats_and_duration(self):
        video = {"codec_type": "video", "codec_name": "h264", "width": 1920,
                 "height": 1080, "avg_frame_rate": "30/1"}
        probe = {"streams": [video], "format": {"duration": "10", "format_name": "mov,mp4"}}
        self.assertEqual(verify_media(probe, "clip"), 10)
        for changes in ({"height": 720}, {"avg_frame_rate": "24/1"}, {"codec_name": "hevc"}):
            with self.subTest(changes=changes), self.assertRaises(ValueError):
                verify_media({**probe, "streams": [{**video, **changes}]}, "clip")
        with self.assertRaisesRegex(ValueError, "audio"):
            verify_media({**probe, "streams": [video, {"codec_type": "audio"}]}, "clip")
        with self.assertRaisesRegex(ValueError, "180"):
            verify_media({**probe, "format": {**probe["format"], "duration": "180"}}, "clip")

    def test_captions_are_exact_and_cover_all_six_clips(self):
        verify_captions(CAPTIONS)
        with self.assertRaisesRegex(ValueError, "captions"):
            verify_captions((*CAPTIONS[:5], CAPTIONS[5].replace("passes", "passed")))


class CheckRefusals(unittest.TestCase):
    def test_refusal_clip_matches_live_audit_updates(self):
        output = Path(__file__).resolve().parents[1] / "evidence/film"
        stem = CLIPS[3]
        with tempfile.TemporaryDirectory() as work:
            with Image.open(output / f"{stem}.png") as still:
                still.crop((50, 167, 964, 944)).save(Path(work) / "still-terminal.png")
            self.assertTrue("Refused: signature" in ocr(Path(work) / "still-terminal.png"),
                            "The refusal still must show Refused: signature")
        _, audit, record = source(output, stem)
        updates = frame_data(audit)[-2:]
        with tempfile.TemporaryDirectory() as work:
            frame = Path(work) / "frame.png"
            for (second, _), count, reply in zip(
                updates, (7, 8), ("Refused: key did not answer", "Refused: signature"),
            ):
                for offset in (0.2, 3.2):
                    elapsed = second - record["start"] + offset
                    with self.subTest(rows=count, second=elapsed):
                        self.assertLess(elapsed, record["duration"])
                        extract_frame(output / f"{stem}.mp4", elapsed, frame)
                        with Image.open(frame) as image:
                            image.crop((50, 167, 964, 944)).save(Path(work) / "terminal.png")
                            image.crop((982, 168, 1882, 943)).save(Path(work) / "audit.png")
                        self.assertIn(reply, ocr(Path(work) / "terminal.png"))
                        verify_audit(ocr(Path(work) / "audit.png"), count, str(count))


if __name__ == "__main__":
    unittest.main()
