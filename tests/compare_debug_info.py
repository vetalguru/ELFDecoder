#!/usr/bin/env python3
"""Checks that ELFDecoder finds the same debug information in real files as readelf and llvm-dwarfdump.

Usage: tests/compare_debug_info.py <ELFDecoder> <readelf> <llvm-dwarfdump> <file>...

readelf is compared for entries, call frames, ranges, locations, macros and names, llvm-dwarfdump for lines.
"""

import argparse
import os
import re
import subprocess
import sys
from collections.abc import Callable, Iterator
from concurrent.futures import ProcessPoolExecutor
from itertools import zip_longest
from pathlib import Path

# The other programs show their names in other words, or only a number.
NAMED = {
    "language",
    "encoding",
    "inline",
    "accessibility",
    "virtuality",
    "calling_convention",
    "defaulted",
    "visibility",
    "identifier_case",
    "ordering",
    "endianity",
    "decimal_sign",
}
Facts = Iterator[tuple]


def run(command: list[str]) -> list[str] | None:
    """The output, or nothing if a program crashed, as llvm-dwarfdump 18 does for m68k."""
    environment = os.environ | {"LC_ALL": "C.UTF-8"}
    result = subprocess.run(command, capture_output=True, env=environment, check=False)  # noqa: S603
    if result.returncode < 0 and "dwarfdump" in command[0]:
        return None
    if result.returncode not in (0, 1):
        sys.exit(f"{command} failed with {result.returncode}: {result.stderr[-2000:]!r}")
    return result.stdout.decode("utf-8", "replace").split("\n")


def number(text: str) -> int | str:
    """A number in any form, or the text itself."""
    try:
        return int(text, 0)
    except ValueError:
        return text


def padded(digits: str) -> str:
    """readelf writes the bytes without zeros in front, but with spaces."""
    return "".join(byte.zfill(2) for byte in digits.split())


def expression(text: str) -> str:
    """The same operations in both programs: without prefixes, zeros in front, and names of types."""
    text = text.replace("DW_OP_", "").replace("GNU_uninit", "uninit").strip()
    text = text.replace(" or HP_unknown", "")
    text = re.sub(r"_index: index (\d+)", r"_index: \1", text)
    text = re.sub(r"_index <(\w+)>", lambda match: f"_index: {int(match[1], 0)}", text)
    text = re.sub(r"(regx|bregx|regval_type): (\d+) \(\w+\)", r"\1: r\2", text)
    text = re.sub(r"convert <(0x)?0>", "convert: generic", text).replace("convert <", "convert: <")
    text = re.sub(r"(const_type: <0x\w+>) +\d+ byte block: ([0-9a-f ]+)", lambda m: f"{m[1]} {padded(m[2])}", text)
    text = re.sub(r"implicit_value:? \d+ byte block: ([0-9a-f ]+)", lambda m: "implicit_value: " + padded(m[1]), text)
    text = re.sub(r"addr: (0x)?([0-9a-f]+)", lambda match: f"addr: {int(match[2], 16):#x}", text)
    # Not every version knows the names of the registers.
    text = re.sub(r"(reg\d+|\br\d+) \([\w.]+\)", r"\1", text)
    return re.sub(r"\s+", " ", text)


def our_info(lines: list[str]) -> Facts:
    for line in lines:
        if match := re.match(r"  ( *)<0x([0-9a-f]+)> (\S+)$", line):
            yield len(match[1]) // 2, int(match[2], 16), match[3]
        elif match := re.match(r" {6} *([\w-]+): (.*)$", line):
            name, value = match.groups()
            if name in NAMED:
                yield name, "named"
            elif value.startswith('"'):
                yield name, value[1:-1].strip()
            elif value.startswith("<"):
                yield name, int(re.match(r"<(0x\w+)>", value)[1], 16)
            elif value.startswith("("):
                yield name, expression(value[1:-1])
            elif value in ("yes", "no"):
                yield name, int(value == "yes")
            elif value.startswith("signature "):
                yield name, int(value.split()[1], 16)
            elif match := re.match(r"(text|address) (\w+) in another file", value):
                yield name, "elsewhere"
            else:
                yield name, number(value.split(" ")[0])


def their_info(lines: list[str]) -> Facts:
    for line in lines:
        if match := re.match(r" <(\w+)><([0-9a-f]+)>: Abbrev Number: \d+ \((?:DW_TAG_)?(.*)\)$", line):
            tag = re.sub(r"^(template_(?:type|value))_param$", r"\1_parameter", match[3])
            yield min(int(match[1]), 32), int(match[2], 16), tag
        elif match := re.match(r"    <[0-9a-f]+>   (?:DW_AT_)?(.+?) *: (.*)$", line):
            yield their_attribute(match[1], match[2])


def their_attribute(name: str, value: str) -> tuple:
    form = ""
    if match := re.match(r"\((\w+)\) ?(.*)$", value):
        form, value = match.groups()
    if match := re.match(r"\((?:index|indexed string|alt indirect string|offset|addr_index)[^)]*\):? ?(.*)$", value):
        value = match[1]
    if name in NAMED:
        return name, "named"
    # This readelf looks for these texts in a wrong place. llvm-dwarfdump is asked instead.
    if form.startswith("strx"):
        return name, ""
    if form in ("strp", "string", "line_strp") or form == "GNU_str_index":
        return name, value.strip()
    if match := re.match(r"(?:<alt )?<(0x[0-9a-f]+)>", value):
        return name, int(match[1], 16)
    if match := re.match(r"\d+ byte block: ((?:[0-9a-f]+ )*)\s*(?:\((.*)\))?", value):
        return name, expression(match[2]) if match[2] is not None else number(padded(match[1]))
    if match := re.match(r"(?:signature)?: (0x\w+)", value):
        return name, int(match[1], 16)
    return name, number(re.split(r"[\t ,]", value)[0])


def our_texts(lines: list[str]) -> Facts:
    offset = 0
    for line in lines:
        if match := re.match(r"  ( *)<0x([0-9a-f]+)> (\S+)$", line):
            offset = int(match[2], 16)
        # Names of Go are not known to llvm-dwarfdump 18.
        elif match := re.match(r" {6} *(?!GO_)([\w-]+): \"(.*)\"$", line):
            yield offset, match[1], match[2].replace("\\", "")


def unescaped(text: str) -> str:
    """llvm-dwarfdump writes letters outside of ASCII as octal numbers of their bytes."""
    data = re.sub(rb"\\([0-7]{3})", lambda match: bytes([int(match[1], 8)]), text.encode())
    return data.decode("utf-8", "replace").replace("\\", "")


def their_texts(lines: list[str]) -> Facts:
    offset = 0
    for line in lines:
        if match := re.match(r"0x([0-9a-f]+): +DW_TAG", line):
            offset = int(match[1], 16)
        elif match := re.match(r" +DW_AT_(?!(?:decl|call)_file|unknown_)(\w+)\t\(\"(.*)\"\)$", line):
            yield offset, match[1], unescaped(match[2])


def compare_info(ours: Facts, theirs: Facts) -> Iterator[tuple]:
    """What only one of the programs can show is left out."""
    for our, their in zip_longest(ours, theirs):
        if our == their or our is None or their is None:
            if our != their:
                yield our, their
            continue
        same_name = our[0] == their[0] and len(our) == len(their)
        if (same_name and (our[1] == "elsewhere" or their[1] in ("<corrupt>", ""))) or their[0] == "Unknown AT value":
            continue
        if "Unknown location op" in str(their[1]):
            continue
        yield our, their


def our_frames(lines: list[str]) -> Facts:
    for line in lines:
        if match := re.match(r"  (0x\w+) common: version (\d+), augmentation \"(.*)\", code alignment (\d+), ", line):
            yield "common", int(match[1], 16), int(match[2]), match[3], int(match[4])
        elif match := re.match(r"  (0x\w+) function (\w+)-(\w+), common at (0x\w+)", line):
            yield "function", *(int(value, 16) for value in match.groups())
        elif match := re.match(r"    ([\w-]+)(?:: )?(.*)$", line):
            yield match[1], frame_operands(match[2])


def frame_operands(text: str) -> tuple:
    text = text.replace("bad register: r-1", "r4294967295")
    if "(" in text and re.search(r"\((\w+(: |;|\)$)|breg)", text) and not re.fullmatch(r"r\d+ \(\S+\).*", text):
        return (expression(text[text.index("(") + 1 : -1]),)
    if text.startswith("(DW_OP_"):
        return (expression(text[1:-1]),)
    text = re.sub(r"\b(r\d+) \(\S+?\)", r"\1", text)
    if "(" in text:
        register, _, rest = text.partition(" ")
        return register, expression(rest.strip("()"))
    text = re.sub(r"\b0x|\+|\bofs\b|\bto\b|\bat\b|\bis\b|\bin\b|\bcfa\b", " ", text)
    return tuple(part.lstrip("0") or "0" for part in text.split())


def their_frames(lines: list[str]) -> Facts:
    common: list = []
    for line in lines:
        if match := re.match(r"([0-9a-f]{8,}) [0-9a-f]+ [0-9a-f]+ CIE", line):
            common = [int(match[1], 16)]
        elif match := re.match(r"  (Version|Augmentation|Code alignment factor): +(.*)", line):
            common.append(match[2].strip('"') if match[1] == "Augmentation" else int(match[2]))
            if len(common) == 4:
                yield "common", *common
        elif match := re.match(r"([0-9a-f]{8,}) [0-9a-f]+ [0-9a-f]+ FDE cie=(\w+) pc=(\w+)\.\.(\w+)", line):
            offset, cie, start, end = (int(value, 16) for value in match.groups())
            yield "function", offset, start, end, cie
        elif match := re.match(r"  DW_CFA_([\w-]+)(?::| |$) ?(.*)$", line):
            yield match[1], frame_operands(match[2].strip())


def our_lists(lines: list[str]) -> Facts:
    """Ranges and locations. The lists are sorted by address, so only their content counts."""
    title = ""
    for line in lines:
        title = line if not line.startswith(" ") else title
        if title.startswith("Addresses"):
            continue
        if match := re.match(r"  ([0-9a-f]+)-([0-9a-f]+)(?: \((.*)\))?$", line):
            yield int(match[1], 16), int(match[2], 16), expression(match[3] or "")


def their_lists(lines: list[str]) -> Facts:
    for line in lines:
        if "view pair" in line or "(base address)" in line:
            continue
        line = re.sub(r"\(start (==|>) end\)|\[without DW_AT_frame_base\]", "", line)
        line = re.sub(r"^ +[0-9a-f]{8} v[0-9a-f]+ v[0-9a-f]+ views at .*", "", line)
        pattern = r" +(?:[0-9a-f]{8} )?([0-9a-f]{8,16}) ([0-9a-f]{8,16}) ?(?:\((.*?)\))?\s*$"
        if match := re.match(pattern, line):
            yield int(match[1], 16), int(match[2], 16), expression(match[3] or "")


def our_spans(lines: list[str]) -> Facts:
    """Only the addresses of lists: llvm-dwarfdump writes expressions in its own way."""
    yield from ((start, end) for start, end, _ in our_lists(lines))


def their_ranges(lines: list[str]) -> Facts:
    for line in lines:
        if match := re.match(r" +\[0x([0-9a-f]+), 0x([0-9a-f]+)\)\)?$", line):
            yield int(match[1], 16), int(match[2], 16)


def their_locations(lines: list[str]) -> Facts:
    for line in lines:
        if match := re.match(r" +\[0x([0-9a-f]+), 0x([0-9a-f]+)\): ", line):
            yield int(match[1], 16), int(match[2], 16)


def our_sets(lines: list[str]) -> Facts:
    title = ""
    for line in lines:
        title = line if not line.startswith(" ") else title
        if title.startswith("Addresses") and (match := re.match(r"  ([0-9a-f]+)-([0-9a-f]+)$", line)):
            yield int(match[1], 16), int(match[2], 16) - int(match[1], 16)


def their_sets(lines: list[str]) -> Facts:
    for line in lines:
        match = re.match(r" {4}([0-9a-f]{8,16}) ([0-9a-f]{8,16}) *$", line)
        if match and set(match[1] + match[2]) != {"0"}:
            yield int(match[1], 16), int(match[2], 16)


def our_macros(lines: list[str]) -> Facts:
    for line in lines:
        if match := re.match(r"  line (\d+) (define|undef) (.*)$", line):
            yield match[2], int(match[1]), match[3].strip().replace("\\\\", "\\")
        elif match := re.match(r"  line (\d+) start file (\d+)", line):
            yield "start_file", int(match[1]), match[2]
        elif match := re.match(r"  import the table at (0x\w+)", line):
            yield "import", int(match[1], 16), ""
        elif line == "  end file":
            yield "end_file", 0, ""


def their_macros(lines: list[str]) -> Facts:
    for line in lines:
        if match := re.match(
            r" DW_MACRO_(?:GNU_)?(define|undef)\w* (?:-|\(with offset \w+\)) lineno ?: (\d+) macro ?: (.*)$", line
        ):
            # This readelf looks for the texts with an index in a wrong place.
            yield match[1], int(match[2]), None if "with offset" in line else match[3].strip()
        elif match := re.match(r" DW_MACINFO_(define|undef) - lineno ?: (\d+) macro ?: (.*)$", line):
            yield match[1], int(match[2]), match[3].strip()
        elif match := re.match(r" DW_MAC\w+_start_file - lineno: (\d+) filenum: (\d+)", line):
            yield "start_file", int(match[1]), match[2]
        elif match := re.match(r" DW_MACRO_(?:GNU_transparent_include|import) - offset : (\w+)", line):
            yield "import", int(match[1], 16), ""
        elif re.match(r" DW_MAC\w+_end_file", line):
            yield "end_file", 0, ""


def our_names(lines: list[str]) -> Facts:
    unit = 0
    for line in lines:
        if match := re.match(r"Names in .* of the unit at (0x\w+)", line):
            unit = int(match[1], 16)
        elif match := re.match(r"  <(0x\w+)> (.*?)(?: \((?:global|static) .*\))?$", line):
            yield int(match[1], 16) - unit, match[2]


def their_names(lines: list[str]) -> Facts:
    for line in lines:
        if match := re.match(r"    ([0-9a-f]+)\s+(?:[gs],\w+ +(?:(?:info|types) +)?)?(.*)$", line):
            yield int(match[1], 16), match[2]


def our_index(lines: list[str]) -> Facts:
    name = ("", "")
    for line in lines:
        if match := re.match(r"  0x([0-9a-f]{8}) (.*)$", line):
            name = match.groups()
        elif match := re.match(r"    (\w+)(?:.*) die_offset 0x([0-9a-f]+)", line):
            yield *name, match[1], int(match[2], 16)


def their_index(lines: list[str]) -> Facts:
    name, tag = ("", ""), ""
    for line in lines:
        if match := re.match(r" +Hash: 0x([0-9A-Fa-f]+)", line):
            name = (match[1].lower().zfill(8), "")
        elif match := re.match(r" +String: 0x[0-9a-f]+ \"(.*)\"$", line):
            name = (name[0], match[1])
        elif match := re.match(r" +Tag: DW_TAG_(\w+)", line):
            tag = match[1]
        elif match := re.match(r" +DW_IDX_die_offset: 0x([0-9a-f]+)", line):
            yield *name, tag, int(match[1], 16)


def our_lines(lines: list[str]) -> Facts:
    for line in lines:
        if match := re.match(r"  ([0-9a-f]+) (\d+):(\d+):(\d+)(.*)$", line):
            flags = set(match[5].split())
            details = {
                name: int((re.findall(rf"{name}-(\d+)", match[5]) or [0])[0]) for name in ("isa", "discriminator")
            }
            words = ("statement", "block", "after-prologue", "epilogue", "end")
            yield (
                int(match[1], 16),
                *map(int, match.group(2, 3, 4)),
                *details.values(),
                *(word for word in words if word in flags),
            )


def their_lines(lines: list[str]) -> Facts:
    words = {
        "is_stmt": "statement",
        "basic_block": "block",
        "prologue_end": "after-prologue",
        "epilogue_begin": "epilogue",
        "end_sequence": "end",
    }
    for line in lines:
        if match := re.match(r"(0x[0-9a-f]{16}) +(\d+) +(\d+) +(\d+) +(\d+) +(\d+) +(\d+) (.*)$", line):
            flags = match[8].split()
            address, row, column, file, isa, discriminator = (number(match[i]) for i in range(1, 7))
            yield address, file, row, column, isa, discriminator, *(new for old, new in words.items() if old in flags)


def compare_lists(ours: Facts, theirs: Facts) -> Iterator[tuple]:
    """readelf finds no lists in files with several sections of entries."""
    our, their = set(ours), set(theirs)
    if their:
        yield from ((entry, None) for entry in sorted(our - their))
        yield from ((None, entry) for entry in sorted(their - our))


def compare_exactly(ours: Facts, theirs: Facts) -> Iterator[tuple]:
    yield from ((our, their) for our, their in zip_longest(ours, theirs) if our != their)


def compare_macros(ours: Facts, theirs: Facts) -> Iterator[tuple]:
    for our, their in compare_exactly(ours, theirs):
        if not our or not their or our[:2] != their[:2] or their[2] is not None:
            yield our, their


Check = tuple[str, Callable, list[str], Callable, Callable]
READELF: list[Check] = [
    ("info", our_info, ["--debug-dump=no-follow-links", "--debug-dump=info"], their_info, compare_info),
    ("frames", our_frames, ["--debug-dump=frames"], their_frames, compare_exactly),
    ("ranges", our_lists, ["--debug-dump=Ranges"], their_lists, compare_lists),
    ("ranges", our_sets, ["--debug-dump=aranges"], their_sets, compare_exactly),
    ("locations", our_lists, ["--debug-dump=loc"], their_lists, compare_lists),
    ("macros", our_macros, ["--debug-dump=macro"], their_macros, compare_macros),
    ("names", our_names, ["--debug-dump=pubnames", "--debug-dump=pubtypes"], their_names, compare_exactly),
]


def compare(job: tuple[str, str, str, str]) -> list[str]:
    program, readelf, dwarfdump, path = job
    problems = []
    is_split = path.endswith((".dwo", ".dwp"))
    checks = [(check, [readelf, "-W", *check[2]]) for check in READELF]
    checks.append((("lines", our_lines, [], their_lines, compare_exactly), [dwarfdump, "--debug-line"]))
    checks.append((("names", our_index, [], their_index, compare_lists), [dwarfdump, "--debug-names"]))
    entries = [dwarfdump, "--debug-info", "--debug-types"]
    checks.append((("info", our_texts, [], their_texts, compare_lists), entries))
    checks.append((("ranges", our_spans, [], their_ranges, compare_lists), entries))
    checks.append((("locations", our_spans, [], their_locations, compare_lists), entries))
    for (part, read_ours, _, read_theirs, compare_facts), command in checks:
        ours = run([program, f"--debug={part}", path])
        theirs = run([*command, path])
        # This readelf looks for lists and texts of split files in a wrong place, and does not know split types.
        is_unknown = part in ("ranges", "locations", "macros") or path.endswith(".dwp")
        if theirs is None or (is_split and command[0] == readelf and is_unknown):
            continue
        # llvm-dwarfdump shows only indexes for the ranges there.
        if is_split and part == "ranges":
            continue
        # Without the addresses that Go counts from, it shows only their distances.
        if any(re.search(r"\((base address index|index into .debug_addr)\) 0+ \(base", line) for line in theirs):
            continue
        if is_split:
            theirs = [re.sub(r"\((loc|rng)listx\) .*", "(strx)", line) for line in theirs]
        differences = list(compare_facts(read_ours(ours), read_theirs(theirs)))
        if differences:
            problems.append(f"{path}: {part}: {len(differences)} differences")
            problems += [f"    ELFDecoder {our}\n    other      {their}" for our, their in differences[:3]]
    return problems


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("program")
    parser.add_argument("readelf")
    parser.add_argument("dwarfdump")
    parser.add_argument("files", nargs="+", type=Path)
    options = parser.parse_args()
    jobs = [(options.program, options.readelf, options.dwarfdump, str(path)) for path in options.files]
    with ProcessPoolExecutor() as pool:
        problems = [problem for found in pool.map(compare, jobs) for problem in found]
    print("\n".join(problems[:200]))
    print(f"{len(jobs)} files compared, {sum(not p.startswith(' ') for p in problems)} differences")
    sys.exit(1 if problems else 0)


if __name__ == "__main__":
    main()
