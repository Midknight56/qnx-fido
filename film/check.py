# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Read back the film and its sources."""

from collections import Counter
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from PIL import Image, ImageOps
import pyte


CLIPS = ("01-unlock", "02-service", "03-expiry", "04-refusals", "05-audit", "06-gate")
CAPTIONS = (
    "One touch of a security key opens service mode on QNX.",
    "The service action works only inside the session.",
    "When the timer ends, the rights are gone.",
    "A wrong key or a replayed answer is refused.",
    "Every unlock and refusal is in the audit log.",
    "Every test passes on a fresh boot.",
)
SIZE = (1920, 1080)
FPS = 30
AUDIT_EVENTS = (
    ("clock_write", "refused_locked"),
    ("verification", "allowed"),
    ("session", "opened"),
    ("clock_write", "allowed"),
    ("session", "expired"),
    ("clock_write", "refused_expired"),
    ("verification", "refused"),
    ("verification", "refused"),
)
SIDE_COUNTS = (0, 1, 3, 4, 5, 6, 7, 8)
AUDIT_RESULT = re.compile(r"\b(?:refused(?:[_ ](?:locked|expired))?|allowed|opened|expired)\b")
BANNED = re.compile(
    r"\b(?:qnx\s+keygate|qemu|libfido2|yubi\w*|solo\w*|nitro\w*|google|feitian|simulated|"
    r"test(?:\s+rig|\w*)?|fake|virtual|sample|software\s+key|softkey|dummy|mock|emulated|t7)\b",
    re.I,
)
TERMINAL_SEQUENCE = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")


def require_clear(text, label):
    if word := BANNED.search(text):
        raise ValueError(f"{label}: blocked word {word[0]!r}")


def cast_data(path):
    header, *events = [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines()]
    if header.get("version") != 2 or not events:
        raise ValueError(f"{path.name}: expected an asciicast v2 recording")
    last = -1
    for second, _, _ in events:
        if second < last:
            raise ValueError(f"{path.name}: cast time is out of order")
        last = second
    return header, [(second, data) for second, kind, data in events if kind == "o"]


def inside(path, folder, label):
    if not path.resolve().is_relative_to(folder.resolve()):
        raise ValueError(f"{label}: source is outside {folder.name}")
    return path


def frame_data(folder):
    entries = json.loads((folder / "frames.json").read_text(encoding="utf-8"))
    if not entries or entries[0][0] != 0:
        raise ValueError(f"{folder.name}: frame times must start at zero")
    last = -1
    for second, filename in entries:
        image = inside(folder / filename, folder, filename)
        if second <= last or image.suffix != ".png" or not image.is_file():
            raise ValueError(f"{folder.name}: invalid frame or capture time")
        last = second
    return entries


def source(output, stem):
    if stem == CLIPS[-1]:
        return None
    manifest = output / f"{stem}.source.json"
    if not manifest.is_file():
        raise ValueError(f"{stem}: missing source manifest")
    record = json.loads(manifest.read_text(encoding="utf-8"))
    raw = output / "raw"
    cast = inside(output / record["cast"], raw, stem)
    folder = inside(output / record["frames"], raw, stem)
    if not cast.is_file():
        raise ValueError(f"{stem}: missing terminal cast")
    if not folder.is_dir():
        raise ValueError(f"{stem}: missing frame folder")
    if record["start"] < 0 or record["duration"] <= 0:
        raise ValueError(f"{stem}: invalid source time")
    header, events = cast_data(cast)
    recorded = "".join(data for _, data in events)
    readable = TERMINAL_SEQUENCE.sub(lambda m: "" if m[0].endswith("m") else " ", recorded)
    require_clear(readable, cast.name)
    screen = pyte.Screen(header["width"], header["height"])
    stream = pyte.Stream(screen)
    for _, data in events:
        stream.feed(data)
        require_clear("\n".join(screen.display), cast.name)
    frame_data(folder)
    return cast, folder, record


def verify_media(probe, label):
    streams = probe["streams"]
    if any(row["codec_type"] == "audio" for row in streams):
        raise ValueError(f"{label}: audio stream")
    if len(streams) != 1 or streams[0]["codec_type"] != "video":
        raise ValueError(f"{label}: expected one video stream")
    stream = streams[0]
    if (stream["codec_name"], stream["width"], stream["height"], stream["avg_frame_rate"]) != (
        "h264", *SIZE, f"{FPS}/1",
    ):
        raise ValueError(f"{label}: expected H.264, 1920 by 1080, 30 frames per second")
    if "mp4" not in probe["format"]["format_name"].split(","):
        raise ValueError(f"{label}: expected MP4")
    duration = float(probe["format"]["duration"])
    if not 0 < duration < 180:
        raise ValueError(f"{label}: expected duration under 180 seconds")
    return duration


def verify_captions(text):
    if tuple(text) != CAPTIONS:
        raise ValueError("The six captions must match exactly")


def timestamp(value):
    seconds, millis = divmod(round(value * 1000), 1000)
    hours, seconds = divmod(seconds, 3600)
    minutes, seconds = divmod(seconds, 60)
    return f"{hours:02d}:{minutes:02d}:{seconds:02d},{millis:03d}"


def caption_file(durations):
    start = 0
    blocks = []
    for number, (duration, caption) in enumerate(zip(durations, CAPTIONS), 1):
        end = start + duration
        blocks.append(f"{number}\n{timestamp(start)} --> {timestamp(end)}\n{caption}")
        start = end
    return "\n\n".join(blocks) + "\n"


def command(*args):
    return subprocess.run(args, check=True, timeout=90, capture_output=True, text=True).stdout


def extract_frame(clip, second, path):
    command("ffmpeg", "-v", "error", "-y", "-ss", str(second), "-i", clip,
            "-frames:v", "1", "-threads", "1", "-update", "1", path)
    if not path.is_file():
        raise ValueError(f"{clip.name}: no frame at {second} seconds")


def ocr(path, mode=11):
    return command("tesseract", path, "stdout", "--psm", str(mode))


def ocr_terminal(path, work):
    """Read the dark terminal panel on its own: next to a light page, a full frame reads badly."""
    crop = Path(work) / "terminal.png"
    with Image.open(path) as image:
        image.crop((50, 167, 964, 944)).save(crop)
    return ocr(crop)


def verify_audit(text, count, label):
    expected = Counter(result for _, result in AUDIT_EVENTS[:count])
    visible = Counter(result.replace(" ", "_") for result in AUDIT_RESULT.findall(text.lower()))
    if visible != expected:
        raise ValueError(f"{label}: expected all {count} audit rows in view, read {sum(visible.values())}")


def still_times(output):
    record = json.loads((output / f"{CLIPS[3]}.source.json").read_text(encoding="utf-8"))
    return {CLIPS[0]: 5, CLIPS[3]: record["still"], CLIPS[5]: 3}


def check(output):
    durations = []
    word_report = []
    checked_folders = set()
    stills = still_times(output)
    with tempfile.TemporaryDirectory(prefix="keygate-film-check.") as work:
        picture = Path(work) / "picture.png"
        caption = Path(work) / "caption.png"
        for index, stem in enumerate(CLIPS):
            clip = output / f"{stem}.mp4"
            live = source(output, stem)
            if live:
                _, folder, record = live
                if folder not in checked_folders:
                    frames = frame_data(folder)
                    counts = (8,) * len(frames) if index == 4 else SIDE_COUNTS
                    if len(frames) != len(counts):
                        raise ValueError(f"{stem}: missing an audit update")
                    text_by_name = {}
                    for (_, name), count in zip(frames, counts):
                        label = f"{folder.name}/{name}"
                        if name not in text_by_name:
                            text_by_name[name] = ocr(folder / name)
                            require_clear(text_by_name[name], label)
                        verify_audit(text_by_name[name], count, label)
                        word_report.append(f"PASS raw frame {label}, {count} audit rows")
                    checked_folders.add(folder)
            probe = json.loads(command("ffprobe", "-v", "error", "-show_format", "-show_streams",
                                       "-of", "json", clip))
            duration = verify_media(probe, stem)
            durations.append(duration)
            if live and abs(duration - record["duration"]) > 1 / FPS:
                raise ValueError(f"{stem}: duration differs from capture")
            for second in range(0, int(duration + 0.999), 2):
                extract_frame(clip, second, picture)
                observed = ocr(picture)
                if index < 4:
                    observed += "\n" + ocr_terminal(picture, work)
                require_clear(observed, f"{stem} at {second}s")
                word_report.append(f"PASS {stem} at {second}s")
                if index < 5:
                    with Image.open(picture) as image:
                        ImageOps.invert(image.convert("L").crop((42, 985, 1878, 1060))).save(caption)
                    if " ".join(ocr(caption, 7).split()) != CAPTIONS[index]:
                        raise ValueError(f"{stem}: caption did not read back at {second}s")
                elif len(re.findall(r"\bPASS\b", observed)) != 10:
                    raise ValueError(f"{stem}: expected ten visible passing rows")
            if stem in stills:
                still = output / f"{stem}.png"
                extract_frame(clip, stills[stem], picture)
                with Image.open(still) as actual, Image.open(picture) as expected:
                    if actual.size != SIZE or actual.tobytes() != expected.tobytes():
                        raise ValueError(f"{stem}: still does not match its video frame")
                observed = ocr(still)
                if index < 4:
                    observed += "\n" + ocr_terminal(still, work)
                require_clear(observed, still.name)
                if stem == CLIPS[3] and not re.search(r"refused", observed, re.I):
                    raise ValueError(f"{stem}: the still must show a refusal")
                word_report.append(f"PASS still {still.name}")
            print(f"PASS {clip.name} {duration:.3f}s")
    total = sum(durations)
    if durations[0] < 10 or total >= 180 or sum(durations[:5]) <= total / 2:
        raise ValueError("Expected ten opening seconds live and a mostly live film under 180 seconds")
    captions = (output / "captions.srt").read_text(encoding="utf-8")
    verify_captions([block.splitlines()[2] for block in captions.strip().split("\n\n")])
    if captions != caption_file(durations):
        raise ValueError("Caption times differ from the videos")
    (output / "word-check.txt").write_text("\n".join(word_report) + "\n", encoding="utf-8")
    print(f"PASS 6 silent clips, 3 stills, 6 captions, {total:.3f}s total")
    print(f"PASS {len(word_report)} frame scans, plus all cast output")


if __name__ == "__main__":
    try:
        check(Path(sys.argv[1]))
    except (ValueError, KeyError, OSError, subprocess.SubprocessError) as error:
        sys.exit(f"FAIL {error}")
