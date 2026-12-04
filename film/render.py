# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Render cast output and browser frames on their recorded clock."""

from functools import cache
from pathlib import Path
import re
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont
import pyte

from check import CAPTIONS, CLIPS, FPS, SIZE, caption_file, cast_data, extract_frame, frame_data, source, still_times


ROOT = Path(__file__).resolve().parents[1]
GATE = ROOT / "evidence/gate/gate-3-runs-2026-12-03.md"
BG = "#f4f5f7"
PANEL = "#ffffff"
EDGE = "#c5cbd3"
TEXT = "#1b1f24"
MUTED = "#4a525c"
MINT = "#0b7a3e"
RED = "#c8102e"
BAND = "#1b1f24"
BAND_TEXT = "#ffffff"
TERMINAL = "#0d0f12"
TERMINAL_TEXT = "#e8ebee"
FONT = Path("/usr/share/fonts/truetype/dejavu")
TITLES = ("Unlock service mode", "Run the service action", "Service access expires",
          "Refuse an untrusted answer", "Read the audit log", "Clean boot results, 3 runs")
GATE_LABELS = (
    ("T0", "64 bytes from host to guest client"),
    ("T1", "Host framing and channels"),
    ("BR", "Host bridge answers INIT and PING with the key"),
    ("T2", "10000 report exchanges"),
    ("IDLE", "Key stays registered for 30 idle seconds"),
    ("T3", "Channel allocation and 1024 byte echo"),
    ("T4", "Key version info through the port"),
    ("T5", "Local unlock and refusal cases"),
    ("T6", "Rights before, during and after a session"),
    ("T7", "100000 transactions, removal and lost replies"),
)


@cache
def font(kind, size):
    return ImageFont.truetype(str(FONT / f"DejaVuSans{kind}.ttf"), size)


def layout(index):
    image = Image.new("RGB", SIZE, BG)
    draw = ImageDraw.Draw(image)
    draw.text((52, 30), "KEYGATE", fill=MINT, font=font("-Bold", 21))
    draw.text((50, 60), TITLES[index], fill=TEXT, font=font("-Bold", 46))
    draw.rectangle((0, 0, 14, 150), fill=MINT if index != 3 else RED)
    if index < 5:
        draw.rectangle((0, 972, SIZE[0], SIZE[1]), fill=BAND)
        draw.text((960, 1022), CAPTIONS[index], fill=BAND_TEXT, font=font("", 34), anchor="mm")
    return image


def browser_panel(image, path, left, width):
    with Image.open(path) as page:
        if page.size != (width, 775):
            raise ValueError(f"Expected a {width} by 775 browser frame, received {page.size}")
        image.paste(page, (left, 168))
        ImageDraw.Draw(image).rectangle((left - 1, 167, left + width, 168 + 775), outline=EDGE, width=1)


def terminal_panel(image, lines, cursor):
    draw = ImageDraw.Draw(image)
    draw.rectangle((50, 167, 964, 944), fill=TERMINAL, outline=TEXT, width=2)
    mono = font("Mono", 18)
    for row, line in enumerate(lines):
        draw.text((69, 198 + row * 29), line, fill=TERMINAL_TEXT, font=mono)
    if cursor:
        row, column = cursor
        x = 69 + mono.getlength(" " * column)
        y = 198 + row * 29
        draw.rectangle((x, y + 18, x + mono.getlength("M"), y + 20), fill="#4ade80")


def live(output, stem, index, work):
    cast, folder, record = source(output, stem)
    header, events = cast_data(cast)
    frames = frame_data(folder)
    base = layout(index)
    if index == 4:
        scenes = []
        previous = None
        for elapsed, name in frames:
            if name == previous:
                continue
            number = round(elapsed * FPS)
            image = base.copy()
            browser_panel(image, folder / name, 60, 1800)
            path = work / f"{stem}-{number:04d}.png"
            image.save(path)
            scenes.append((path, number))
            previous = name
        return scenes, record["duration"]

    screen = pyte.Screen(header["width"], header["height"])
    terminal = pyte.Stream(screen)
    replies = captures = 0
    scenes = []
    previous = None
    for number in range(record["duration"] * FPS):
        elapsed = record["start"] + number / FPS
        while replies < len(events) and events[replies][0] + record["cast_origin"] <= elapsed:
            terminal.feed(events[replies][1])
            replies += 1
        while captures + 1 < len(frames) and frames[captures + 1][0] <= elapsed:
            captures += 1
        text = tuple(line.rstrip() for line in screen.display)
        cursor = None if screen.cursor.hidden else (screen.cursor.y, screen.cursor.x)
        name = frames[captures][1]
        state = text, cursor, name
        if state != previous:
            image = base.copy()
            terminal_panel(image, text, cursor)
            browser_panel(image, folder / name, 982, 900)
            path = work / f"{stem}-{number:04d}.png"
            image.save(path)
            scenes.append((path, number))
            previous = state
    return scenes, record["duration"]


def gate(work):
    runs = re.findall(r"^\| \d \| \w+ \| [^|]+ \| \d+ \| 10 of 10 \| PASS \| \[table\]\(([^)]+)\) \|$",
                      GATE.read_text(encoding="utf-8"), re.M)
    if len(runs) != 3:
        raise ValueError("The gate receipt must list three passing runs")
    for run in runs:
        rows = re.findall(r"^\| (\w+) \| [^\n|]+ \| (PASS|RED) \|$",
                          (GATE.parent / run).read_text(encoding="utf-8"), re.M)
        if rows != [(name, "PASS") for name, _ in GATE_LABELS]:
            raise ValueError(f"{run} must have the ten passing rows in order")
    image = layout(5)
    draw = ImageDraw.Draw(image)
    draw.rectangle((52, 151, 1868, 999), fill=PANEL, outline=EDGE, width=2)
    label = font("-Bold", 27)
    for x, word in ((104, "Row"), (252, "Check"), (1560, "Runs")):
        draw.text((x, 181), word, fill=MUTED, font=label)
    for index, (_, check) in enumerate(GATE_LABELS, 1):
        top = 228 + (index - 1) * 72
        draw.line((104, top, 1816, top), fill=EDGE, width=2)
        draw.text((107, top + 17), f"{index:02}", fill=TEXT, font=font("Mono", 30))
        draw.text((252, top + 17), check, fill=TEXT, font=font("", 30))
        draw.text((1560, top + 17), "PASS 3 of 3", fill=MINT, font=label)
    path = work / "gate.png"
    image.save(path)
    return [(path, 0)], 9


def encode(scenes, duration, clip, work):
    ends = [start for _, start in scenes[1:]] + [duration * FPS]
    entries = [
        f"file {path.name}\noption framerate {FPS}\nduration {(end - start) / FPS:.9f}\n"
        for (path, start), end in zip(scenes, ends)
    ]
    entries.append(f"file {scenes[-1][0].name}\noption framerate {FPS}\n")
    manifest = work / f"{clip.stem}.concat"
    manifest.write_text("".join(entries), encoding="ascii")
    subprocess.run([
        "ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", manifest,
        "-t", str(duration), "-vf", f"fps={FPS}:start_time=0", "-an", "-c:v", "libx264",
        "-threads", "3", "-preset", "fast", "-crf", "17", "-pix_fmt", "yuv420p",
        "-movflags", "+faststart", clip,
    ], check=True, timeout=120)


def render(work):
    output = work / "media"
    stills = still_times(output)
    durations = []
    for index, stem in enumerate(CLIPS):
        scenes, duration = gate(work) if index == 5 else live(output, stem, index, work)
        clip = output / f"{stem}.mp4"
        encode(scenes, duration, clip, work)
        if stem in stills:
            extract_frame(clip, stills[stem], output / f"{stem}.png")
        durations.append(duration)
        print(f"Rendered {clip.name}")
    (output / "captions.srt").write_text(caption_file(durations), encoding="utf-8")


if __name__ == "__main__":
    render(Path(sys.argv[1]))
