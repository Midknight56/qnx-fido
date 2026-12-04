"""Check the private draft and its evidence from any working directory."""
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0

import re
import sys
from pathlib import Path
from urllib.parse import unquote, urlsplit


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SECTIONS = (
    "Judging criteria at a glance",
    "In short",
    "What it does",
    "How it was built",
    "Challenges",
    "What we learned",
    "What is next",
    "Built with",
    "Codelab",
    "Video guide",
)
CRITERIA = (
    "Technological Implementation",
    "Design",
    "Potential Impact",
    "Innovation & AI Creativity",
)
LINK = re.compile(r"\[([^\]\n]+)\]\(([^\s)]+)\)")
NUMBER = re.compile(r"(?<![\w.,])\d+(?:,\d{3})*(?:\.\d+)?(?!\w|[.,]\d)")
ROW = re.compile(r"\*\*(.+?)\.\*\* (.+)")
# AI, model and agent are plain words in the criteria and the text. Vendor names and team roles are not.
BANNED = re.compile(
    r"\b(?:chatg[p]t|co[d]ex|clau[d]e|gem[i]ni|cop[i]lot|gp[t]|open[a]i|anthrop[i]c|"
    r"worker|lane|lead|l3-sol-[a-e]|as[t]ra|sol)s?\b",
    re.IGNORECASE,
)
OPENING_BANNED = re.compile(r"\b(?:simulated|samples?|fake|test\s+data)\b", re.IGNORECASE)
WORD_DASH = re.compile(r"(?<=[^\W\d_])[-\u2010-\u2015](?=[^\W\d_])")
TAGLINE_LINK = re.compile(r"\s*\[[^\]\n]+\]\([^\s)]+\)")
DATA_LINKS = set()


def prose(markdown):
    markdown = LINK.sub(r"\1", markdown)
    return re.sub(r"<!--.*?-->|`[^`\s]*/[^`\s]+`", "", markdown, flags=re.S)


def numbers(markdown):
    return {match.replace(",", "") for match in NUMBER.findall(markdown)}


def repository_file(target):
    url = urlsplit(target)
    if url.scheme or url.netloc or not url.path:
        return None
    path = (HERE / unquote(url.path)).resolve()
    if path.is_relative_to(ROOT) and path.is_file():
        return path
    return None


def check_criteria(section):
    rows = [ROW.fullmatch(line) for line in section.splitlines() if line.strip()]
    if len(rows) != len(CRITERIA) or any(row is None for row in rows):
        return ["expected four criteria rows, with the exact names in order"], ""
    if tuple(row[1] for row in rows) != CRITERIA:
        return ["criteria names or order are incorrect"], ""

    readme = (ROOT / "README.md").read_text(encoding="utf-8")
    block = re.split(r"^#{1,2} Judging criteria at a glance\s*$", readme, maxsplit=1, flags=re.M)[-1]
    readme_rows = dict(ROW.findall(block.split("\n## ", 1)[0]))
    errors = []
    for name, body in (row.groups() for row in rows):
        proof = body.split("Check it:", 1)
        paths = [repository_file(target) for _, target in LINK.findall(proof[-1])] if len(proof) == 2 else []
        if not paths or None in paths:
            errors.append(f"{name}: expected Check it links to repository files")
            continue
        missing = numbers(prose(body)) - numbers(prose(readme_rows.get(name, "")))
        if missing:
            errors.append(f"{name}: {', '.join(sorted(missing))} absent from the README criterion")
    return errors, "\n".join(row[2] for row in rows)


def caption_lines():
    captions = (ROOT / "evidence/film/captions.srt").read_text(encoding="utf-8")
    lines = []
    for item in re.split(r"\n\s*\n", captions.strip()):
        _, time_range, *caption = item.splitlines()
        start = time_range.split(" --> ", 1)[0]
        hours, minutes, seconds = start.split(":")
        seconds = seconds.removesuffix(",000").replace(",", ".")
        lines.append(f"- {int(hours) * 60 + int(minutes)}:{seconds} {' '.join(caption)}")
    return lines


def check(text):
    blocks = re.split(r"^## (.+)$", text, flags=re.M)
    headings = blocks[1::2]
    sections = dict(zip(headings, blocks[2::2]))
    errors = []
    if tuple(headings) != SECTIONS or any(not part.strip() for part in blocks[2::2]):
        errors.append("sections are missing, empty, repeated or out of order")

    opening = [line.strip() for line in blocks[0].splitlines() if line.strip()]
    if len(opening) != 3 or opening[0] != "# Keygate":
        errors.append("expected the title, tagline and character count before the criteria")
    else:
        length = len(TAGLINE_LINK.sub("", opening[1]))
        if length >= 200 or opening[1].startswith("<!--"):
            errors.append("tagline must have 1 to 199 characters")
        if opening[2] != f"<!-- {length} characters -->":
            errors.append("tagline character count is incorrect")

    criteria_errors, criteria_prose = check_criteria(sections.get(SECTIONS[0], ""))
    errors.extend(criteria_errors)
    opening_sections = [sections.get(name, "") for name in SECTIONS[1:4]]
    start = prose("\n".join([blocks[0], criteria_prose, *opening_sections]))
    plain = prose("\n".join([blocks[0], criteria_prose, *blocks[4::2], *headings]))
    if match := OPENING_BANNED.search(start):
        errors.append(f"banned opening word: {match[0]}")
    if match := BANNED.search(plain):
        errors.append(f"banned word: {match[0]}")
    if WORD_DASH.search(plain):
        errors.append("dash between words")
    if plain.count("It has not yet been tested with a physical security key.") != 1:
        errors.append("expected the honest test statement once")
    if re.search(r"tested\s+(?:on|with)\s+(?:a\s+)?(?:real|physical)\s+(?:security\s+)?key", plain.replace("It has not yet been tested with a physical security key.", ""), re.I):
        errors.append("claims a physical device test")

    for _, target in LINK.findall(text):
        if target not in DATA_LINKS and repository_file(target) is None:
            errors.append(f"missing or invalid repository path: {target}")

    codelab = sections.get("Codelab", "")
    labs = LINK.findall(codelab)
    lab = repository_file(labs[0][1]) if len(labs) == 1 else None
    if lab is None or lab.parent.parent != ROOT / "codelab" or lab.stem != lab.parent.name:
        errors.append("codelab must link to its Markdown file")
    else:
        title = next(line[2:] for line in lab.read_text(encoding="utf-8").splitlines() if line.startswith("# "))
        if lab.relative_to(ROOT).as_posix() not in codelab or title not in codelab:
            errors.append("codelab path or title is missing")

    guide = [line.strip() for line in sections.get("Video guide", "").splitlines() if line.strip()]
    if guide != caption_lines():
        errors.append("video guide times or wording differ from captions.srt")
    return errors


def main():
    draft = HERE / "DRAFT.md"
    errors = check(draft.read_text(encoding="utf-8")) if draft.is_file() else ["draft is missing"]
    for error in errors:
        print(f"FAIL: {error}")
    if errors:
        return 1
    print("PASS: draft fields, wording, evidence links and video captions")
    return 0


if __name__ == "__main__":
    sys.exit(main())
