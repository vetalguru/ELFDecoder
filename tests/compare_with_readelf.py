#!/usr/bin/env python3
"""Checks that ELFDecoder finds the same in real files as readelf.

Usage: tests/compare_with_readelf.py <ELFDecoder> <readelf> <file, directory or static library>...

Both programs show all they know, their output is brought to one form, and any difference is an error. Files that are
not ELF files are skipped.
"""

import argparse
import os
import re
import subprocess
import sys
from collections.abc import Iterator
from concurrent.futures import ProcessPoolExecutor
from itertools import zip_longest
from pathlib import Path

# A static library has many files in it.
BATCH = 4
# readelf shows the name of an indirect function in place of its address.
INDIRECT = "indirect "
# For these two readelf explains the addend instead of showing the symbol.
ALPHA_SPECIAL = ("R_ALPHA_LITUSE", "R_ALPHA_GPDISP")
# What a file says, by the name of a part. All numbers are integers or strings without padding.
Facts = dict[str, list]


def run(command: list[str]) -> str:
    environment = os.environ | {"LC_ALL": "C.UTF-8"}
    result = subprocess.run(command, capture_output=True, env=environment, check=False)  # noqa: S603
    if result.returncode not in (0, 1):
        sys.exit(f"{command[0]} failed with {result.returncode}: {result.stderr[-2000:]!r}")
    text = result.stdout.decode("utf-8", "replace") + "\n"
    # readelf cuts some very long names.
    return re.sub(r"([^\s\[\]]{250})[^\s\[\]]+", r"\1", text)


def split_files(output: str) -> list[tuple[str, list[str]]]:
    """Both programs write "File: <name>" before each of several files, and before each one in a static library."""
    parts = re.split(r"^File: (.*)\n", output, flags=re.MULTILINE)
    files = [(name, text.split("\n")) for name, text in zip(parts[1::2], parts[2::2], strict=True)]
    # readelf also names the files that it cannot show.
    return [(name, lines) for name, lines in files if any(line.lower().startswith("elf header") for line in lines)]


def number(text: str) -> int:
    return int(text, 0)


def unescape(name: str) -> str:
    """readelf writes a control character as ^A, and a backslash as it is."""
    name = re.sub(r"(?<!\\)\\x([01][0-9a-f])", lambda code: "^" + chr(int(code[1], 16) + 0x40), name)
    return name.replace("\\\\", "\\")


def read_ours(lines: list[str]) -> Facts:
    facts: Facts = {}
    part = ""
    for line in lines:
        if not line.startswith(" "):
            part = line
            if match := re.match(r"(Symbols|Relocations|Notes) in (.*?)(?: for .*)?: \d+", line):
                facts.setdefault(match[1], [])
                facts[match[1]].append(f"table {match[2]}")
            elif match := re.match(r"Attributes in .* by (aeabi|riscv|gnu|ARC)(.*?):? \d+", line):
                facts.setdefault("Attributes", []).append((match[1], match[2]))
            elif match := re.match(r"Interpreter: (.*)", line):
                facts["Interpreter"] = [match[1]]
            elif match := re.match(r"Hash table (.*?)(?: \(GNU\))?: \d+ symbols in (\d+) buckets", line):
                facts.setdefault("Hash", []).append((match[1], int(match[2])))
            continue
        if part == "ELF header":
            key, value = line.strip().split(":", 1)
            facts.setdefault("Header", []).append((key, value.strip()))
        elif part.startswith("Program headers"):
            if match := re.match(r"  (\S+) +(0x\w+) (0x\w+) +(0x\w+) +(0x\w+) (0x\w+) ([R-][W-][X-]) (0x\w+)$", line):
                facts.setdefault("Segments", []).append(
                    # readelf cuts long names.
                    (
                        match[1][:14],
                        *map(number, match.group(2, 3, 4, 5, 6)),
                        match[7].replace("-", ""),
                        number(match[8]),
                    )
                )
        elif part == "Sections in the segments:":
            facts.setdefault("Mapping", []).append(unescape(line).split()[2:])
        elif part.startswith("Sections"):
            pattern = (
                r" +(\d+) (.*?) +(\S+) +([0-9a-f]{8,16}) ([0-9a-f]{8,}) ([0-9a-f]{8,}) ([0-9a-f]{3,}) (\w*)"
                r" +(\d+) +(\d+) +(\d+)$"
            )
            if match := re.match(pattern, line):
                name, kind = unescape(match[2]), match[3]
                numbers = [int(value, 16) for value in match.group(4, 5, 6, 7)]
                facts.setdefault("Sections", []).append(
                    (int(match[1]), name, kind, *numbers, match[8], *map(int, match.group(9, 10, 11)))
                )
        elif part.startswith("Section groups"):
            if match := re.match(r"  (\S+) \[(.*)\]( COMDAT)?", line):
                facts.setdefault("Groups", []).append((match[1], match[2], bool(match[3])))
            elif match := re.match(r" {4} *(\d+) (.*)", line):
                facts["Groups"].append((int(match[1]), match[2]))
        elif part.startswith("Symbols in"):
            pattern = r" +(\d+) ([0-9a-f]{8,16}) +(\d+) (\S+) +(\S+) +(\S+) +(\S+)(?: (.*?))?( \[other: \w+\])?$"
            if match := re.match(pattern, line):
                facts["Symbols"].append(
                    (
                        int(match[1]),
                        int(match[2], 16),
                        int(match[3]),
                        *match.group(4, 5, 6, 7),
                        unescape(match[8] or ""),
                    )
                )
        elif part.startswith("Dynamic section"):
            tag, _, value = line.strip().partition(" ")
            facts.setdefault("Dynamic", []).append((tag, value.strip()))
        elif part.startswith("Relocations in"):
            if match := re.match(r"  ([0-9a-f]{8,16})$", line):
                facts["Relocations"].append(int(match[1], 16))
            elif match := re.match(r"  ([0-9a-f]{8,16}) ([0-9a-f]{8,16}) (\S+)(?: +(.*))?$", line):
                target = unescape(re.sub(r"^\+ ", "", match[4] or ""))
                facts["Relocations"].append((int(match[1], 16), int(match[2], 16), match[3], target))
        elif part.startswith("Notes in"):
            if match := re.match(r"  (.*?), (.*?): (.*)", line):
                facts["Notes"].append((match[1], match[2], match[3]))
        elif re.match(r"Attributes in .* by (aeabi|riscv|gnu|ARC)", part):
            facts["Attributes"].append(line.strip())
        elif part.startswith("Hash table") and (match := re.match(r"  buckets with (\d+) symbols: (\d+)", line)):
            facts["Hash"].append((int(match[1]), int(match[2])))
    return facts


def read_header(lines: list[str]) -> Iterator[tuple[str, str]]:
    raw = dict(re.match(r"  (.*?): +(.*?) *$", line).groups() for line in lines if re.match(r"  \S.*?: ", line))
    entries = {
        "Magic": raw["Magic"],
        "Class": raw["Class"],
        "Data encoding": raw["Data"].split(", ")[1],
        "Entry point": raw["Entry point address"],
        "Flags": raw["Flags"],
        "Header size": raw["Size of this header"].replace("(bytes)", "bytes"),
        "Type": raw["Type"].split(" (")[0],
        "Machine": raw["Machine"],
    }
    pie = "Position-Independent" in raw["Type"]
    entries["PIE"] = str(pie)
    for ours, count, size, start in (
        ("Program headers", "Number of program headers", "Size of program headers", "Start of program headers"),
        ("Section headers", "Number of section headers", "Size of section headers", "Start of section headers"),
    ):
        # A number that does not fit into the header is in brackets.
        counted = re.sub(r"\d+ \((\d+)\)", r"\1", raw[count])
        offset = raw[start].split()[0]
        entries[ours] = f"{counted} of {raw[size].split()[0]} bytes at offset {offset}"
    entries["Section with names"] = re.sub(r"\d+ \((\d+)\)", r"\1", raw["Section header string table index"])
    yield from entries.items()


READELF_MACHINES = {
    "Advanced Micro Devices X86-64": "AMD x86-64",
    "MIPS R3000": "MIPS",
    "HPPA": "HP PA-RISC",
    "MC68000": "Motorola 68000",
    "Renesas / SuperH SH": "Hitachi SH",
    "Sparc": "SPARC",
    "Sparc v8+": "SPARC 32+",
    "Sparc v9": "SPARC V9",
}


def normalize_header(entries: list[tuple[str, str]]) -> dict[str, str]:
    header = dict(entries)
    header.setdefault("PIE", str("position-independent" in header["Type"]))
    header["Type"] = header["Type"].split(" (")[0]
    header["Machine"] = READELF_MACHINES.get(header["Machine"], header["Machine"])
    for key in ("OS/ABI", "Version"):
        header.pop(key, None)
    return header


def read_note(lines: list[str]) -> tuple[str, str, str]:
    """The first line has the owner, the size, the type and sometimes the text, the text goes on in the next ones."""
    match = re.match(r"  (.*?) +0x[0-9a-f]{8}\t(.*)", lines[0])
    owner, rest = match.groups()
    kind, *texts = [text.strip() for text in [*rest.split("\t"), *lines[1:]] if text.strip()]
    text = " ".join(texts)
    if owner == "GNU" and "BUILD_ID" in kind:
        return owner, "build ID", text.removeprefix("Build ID: ")
    if owner == "GNU" and "ABI_TAG" in kind:
        return owner, "ABI tag", re.sub(r"OS: (.*), ABI: ", r"\1 ", text)
    if owner == "GNU" and "PROPERTY" in kind:
        return owner, "properties", text.removeprefix("Properties: ")
    return owner, "", ""


def read_theirs(lines: list[str]) -> Facts:
    facts: Facts = {}
    part = ""
    header: list[str] = []
    for index, line in enumerate(lines):
        if line and not re.match(r"[ 0-9]", line):
            part = line
            if match := re.match(r"Symbol table '(.*)' contains", line):
                facts.setdefault("Symbols", []).append(f"table {match[1]}")
            elif match := re.match(r"Relocation section '(.*)' at offset", line):
                facts.setdefault("Relocations", []).append(f"table {match[1]}")
            elif match := re.match(r"Displaying notes found in: (.*)", line):
                facts.setdefault("Notes", []).append(f"table {match[1]}")
            elif match := re.match(r"(COMDAT )?group section \[ *\d+\] `(.*)' \[(.*)\] contains", line):
                facts.setdefault("Groups", []).append((match[2], match[3], bool(match[1])))
            elif match := re.match(r"Attribute Section: (.*)", line):
                facts.setdefault("Attributes", []).append((match[1], ""))
            elif match := re.match(r"Histogram for (?:`(.*)' )?bucket list length \(total of (\d+) bucket", line):
                facts.setdefault("Hash", []).append((match[1] or ".hash", int(match[2])))
            continue
        if part == "ELF Header:":
            header.append(line)
        elif part == "Program Headers:":
            pattern = r"  (.+?) +(0x\w+) (0x\w+) (0x\w+) (0x\w+) (0x\w+) (.{3}) (0x\w+|\d+)$"
            if match := re.match(pattern, line):
                name = match[1].replace("LOOS+0x", "").replace("LOPROC+0x", "")
                flags = match[7].replace("E", "X").replace(" ", "")
                facts.setdefault("Segments", []).append(
                    (name, *map(number, match.group(2, 3, 4, 5, 6)), flags, number(match[8]))
                )
            elif match := re.match(r" +\[Requesting program interpreter: (.*)\]", line):
                facts["Interpreter"] = [match[1]]
            elif match := re.match(r"   \d\d(?: +(.*))?$", line):
                facts.setdefault("Mapping", []).append((match[1] or "").split())
        elif part == "Section Headers:":
            pattern = (
                r"  \[ *(\d+)\] (.*?) +(\S+) +([0-9a-f]{8}|[0-9a-f]{16}) ([0-9a-f]{6,}) ([0-9a-f]{6,}) ([0-9a-f]{2,})"
                r" +([A-Za-z]*) +(\d+) +(\d+) +(\d+)$"
            )
            if match := re.match(pattern, line):
                numbers = [int(value, 16) for value in match.group(4, 5, 6, 7)]
                facts.setdefault("Sections", []).append(
                    (int(match[1]), match[2], match[3], *numbers, match[8], *map(int, match.group(9, 10, 11)))
                )
        elif "group section" in part:
            if match := re.match(r" +\[ *(\d+)\] +(.*)", line):
                facts["Groups"].append((int(match[1]), match[2]))
        elif part.startswith("Symbol table"):
            pattern = r" *(\d+): ([0-9a-f]+) +(\w+) (\S+) +(\S+) +(\S+)(?: +\[.*?\])? +(\S+)(?: (.*))?$"
            if match := re.match(pattern, line):
                name = re.sub(r" \(\d+\)$", "", match[8] or "")
                size = number(match[3])
                facts["Symbols"].append(
                    (int(match[1]), int(match[2], 16), size, *match.group(4, 5, 6, 7), name.strip())
                )
        elif part.startswith("Dynamic section"):
            if match := re.match(r" 0x[0-9a-f]+ \((.*?)\) *(.*)$", line):
                facts.setdefault("Dynamic", []).append((match[1], match[2].strip()))
        elif part.startswith("Relocation section"):
            read_relocation(line, facts)
        elif part.startswith("Displaying notes"):
            if re.match(r"  \S.* 0x[0-9a-f]{8}\t", line):
                end = next(i for i in range(index + 1, len(lines)) if not re.match(r"  ? ?\s", lines[i]))
                text = [following for following in lines[index + 1 : end] if not re.match(r"  \S", following)]
                facts["Notes"].append(read_note([line, *text]))
        elif part == "File Attributes" and line.startswith("  "):
            facts["Attributes"].append(re.sub(r"(stack_align: \d+)-bytes", r"\1", line.strip()))
        elif part.startswith("Histogram") and (match := re.match(r" +(\d+) +(\d+) +\(", line)):
            facts["Hash"].append((int(match[1]), int(match[2])))
    facts["Header"] = list(read_header(header))
    return facts


def read_relocation(line: str, facts: Facts) -> None:
    if match := re.match(r" +Type[23]: (\S+)", line):
        offset, info, kind, target = facts["Relocations"][-1]
        facts["Relocations"][-1] = (offset, info, f"{kind}/{match[1]}", target)
    elif match := re.match(r"([0-9a-f]+)$", line):
        facts["Relocations"].append(int(match[1], 16))
    elif match := re.match(r"([0-9a-f]{8,16}) +([0-9a-f]{8,16}) +(R_\S+|unrecognized: \w+)(?: +(.*?))? *$", line):
        target = re.sub(r"^([0-9a-f]{8,16}) +", r"\1 ", match[4] or "")
        target = re.sub(r"^(\S+)\(\) +(?=\1)", INDIRECT, target)
        facts["Relocations"].append((int(match[1], 16), int(match[2], 16), match[3], target))


def normalize_dynamic(entry: tuple[str, str]) -> tuple[str, str]:
    tag, value = entry[0].removeprefix("DT_"), entry[1]
    if match := re.search(r": \[(.*)\]$", value):
        return tag, match[1]
    value = value.removeprefix("Flags: ").replace(" (bytes)", "").replace(" bytes", "")
    if tag == "MIPS_FLAGS":
        return tag, ""
    if re.fullmatch(r"\d+|0x[0-9a-f]+", value):
        return tag, str(number(value))
    return tag, value


# Sections of LLVM, which readelf shows as numbers.
LLVM_SECTIONS = {"LLVM_ODRTAB": "fff4c00", "LLVM_ADDRSIG": "fff4c03", "LLVM_BB_ADDR_MAP": "fff4c0a"}


def normalize_section(section: tuple) -> tuple:
    values = list(section)
    # Letters that only one of the programs has, or has for other bits.
    values[7] = "".join(sorted(re.sub("[xopORDEl]", "", values[7])))
    if values[2].startswith("LLVM_"):
        values[2] = LLVM_SECTIONS.get(values[2], values[2])
    values[2] = re.sub(r"^LOOS\+0x|^LOPROC\+0x|^0x[67]0*", "", values[2])
    return tuple(values)


def normalize_relocation(relocation: object) -> object:
    if not isinstance(relocation, tuple):
        return relocation
    offset, info, kind, target = relocation
    kind = kind.removesuffix("/R_MIPS_NONE/R_MIPS_NONE")
    target = re.sub(r"^0+ ?(?=\+ |$)", "", target)
    target = re.sub(r"\+ (f{8,}[0-9a-f]+)$", lambda number: f"- {2**64 - int(number[1], 16):x}", target)
    return offset, info, kind, re.sub(r"^\+ |^- (?=\w+$)", lambda sign: sign[0].strip("+ "), target).strip()


def hide_unknown(ours: object, theirs: object) -> object:
    """Leaves out what readelf does not show."""
    if isinstance(ours, tuple) and isinstance(theirs, tuple) and len(ours) == len(theirs):
        if ours[-2] in ALPHA_SPECIAL:
            return (*ours[:-1], theirs[-1])
        if isinstance(theirs[-1], str) and theirs[-1].startswith(INDIRECT):
            return (*ours[:-1], INDIRECT + ours[-1].partition(" ")[2])
        if theirs == (ours[0], ""):
            return theirs
    return ours


def normalize_note(note: object) -> object:
    if not isinstance(note, tuple):
        return note
    owner, kind, text = note
    if kind not in ("build ID", "ABI tag", "properties"):
        return owner, "", ""
    # This readelf does not know guarded control stacks yet.
    return owner, kind, re.sub(r"[, ]+", " ", text.replace("<unknown: 4>", "GCS"))


def normalize_hashes(entries: list[tuple]) -> list[list[tuple]]:
    """Makes one list for each table: its name, then the lengths of its chains."""
    tables: list[list[tuple]] = []
    for entry in entries:
        if isinstance(entry[0], str):
            tables.append([entry])
        elif entry[1] != 0:
            tables[-1].append(entry)
    # readelf leaves out a table without symbols.
    return sorted(table for table in tables if any(length != 0 for length, _ in table[1:]))


def normalize(facts: Facts) -> Facts:
    return {
        "Header": sorted(normalize_header(facts["Header"]).items()),
        "Interpreter": facts.get("Interpreter", []),
        "Segments": facts.get("Segments", []),
        "Mapping": facts.get("Mapping", []),
        "Sections": [normalize_section(section) for section in facts.get("Sections", [])],
        "Groups": facts.get("Groups", []),
        "Symbols": facts.get("Symbols", []),
        "Dynamic": [normalize_dynamic(entry) for entry in facts.get("Dynamic", [])],
        "Relocations": [normalize_relocation(entry) for entry in facts.get("Relocations", [])],
        "Notes": [normalize_note(note) for note in facts.get("Notes", [])],
        "Hash": normalize_hashes(facts.get("Hash", [])),
        "Attributes": facts.get("Attributes", []),
    }


def compare(job: tuple[str, str, list[str]]) -> tuple[int, list[str]]:
    program, readelf, paths = job
    # An extra name makes sure that there are several files, so that both programs show their names.
    all_files = [*paths, paths[0]]
    ours = split_files(run([program, "--all", *all_files]))
    theirs = split_files(run([readelf, "-W", "-h", "-l", "-S", "-g", "-s", "-d", "-r", "-n", "-I", "-A", *all_files]))
    problems = []
    if [name for name, _ in ours] != [name for name, _ in theirs]:
        problems.append(f"{paths[0]} and others: the programs show different files")
    for (path, our_lines), (_, their_lines) in zip(ours, theirs, strict=False):
        our_facts, their_facts = normalize(read_ours(our_lines)), normalize(read_theirs(their_lines))
        for part, expected in their_facts.items():
            found = [hide_unknown(ours, theirs) for ours, theirs in zip_longest(our_facts[part], expected)]
            found = found[: len(our_facts[part])]
            if found == expected:
                continue
            pairs = [(a, b) for a, b in zip(found, expected, strict=False) if a != b][:3]
            problems.append(f"{path}: {part}: {len(found)} and {len(expected)} entries")
            problems += [f"    ELFDecoder {a}\n    readelf    {b}" for a, b in pairs]
    return len(ours) - 1, problems


def find_files(roots: list[Path]) -> Iterator[Path]:
    for root in roots:
        candidates = sorted(root.rglob("*")) if root.is_dir() else [root]
        for path in candidates:
            if path.is_file() and not path.is_symlink():
                with path.open("rb") as file:
                    if file.read(8).startswith((b"\x7fELF", b"!<arch>\n")):
                        yield path


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("program")
    parser.add_argument("readelf")
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--at-least", type=int, default=1, help="fail if there are fewer files")
    options = parser.parse_args()

    with ProcessPoolExecutor() as pool:
        files = [str(path) for path in find_files(options.paths)]
        batches = [files[i : i + BATCH] for i in range(0, len(files), BATCH)]
        jobs = [(options.program, options.readelf, batch) for batch in batches]
        count = 0
        problems: list[str] = []
        for done, found in pool.map(compare, jobs):
            count += done
            problems += found
    print("\n".join(problems[:200]))
    print(f"{count} files compared, {sum(not p.startswith(' ') for p in problems)} differences")
    if problems or count < options.at_least:
        sys.exit(1)


if __name__ == "__main__":
    main()
