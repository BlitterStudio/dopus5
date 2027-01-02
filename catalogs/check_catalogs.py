#!/usr/bin/env python3
"""Validate Directory Opus 5 catalog files (.cd/.ct) and report missing strings.

Hard validation errors (exit code 1):
  - Malformed entries or duplicate message IDs in .cd or .ct files
  - Duplicate .cd basenames under source/ or orphan .ct files in catalogs/
  - Missing or inconsistent "## language" directives inside a language folder
  - Orphan message IDs in .ct files that do not exist in their .cd file
  - Empty translations for non-empty .cd strings
  - printf / RawDoFmt placeholder mismatches or lone '%' characters
  - Translations violating (id/min/max) length bounds in the .cd file

Completeness report (non-blocking unless --fail-on-missing is passed):
  - Summarizes missing .ct files and missing entries per language
  - Skips OBSOLETE* entries and *_LAST list sentinel markers
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path
import re
import sys


REPO_ROOT = Path(__file__).resolve().parents[1]
SOURCE_DIR = REPO_ROOT / "source"
CATALOGS_DIR = REPO_ROOT / "catalogs"

IGNORED_CD_STEMS = {"oldconfigopus"}
CD_HEADER_RE = re.compile(r"^([A-Za-z_][A-Za-z0-9_]*)\s*\(([^)]*)\)\s*$")
CT_HEADER_RE = re.compile(r"^([A-Za-z_][A-Za-z0-9_]*)\s*$")
# Match literal "%%" first so it never swallows the next conversion specifier.
FORMAT_RE = re.compile(
    r"%%|%[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:ll|l|h)?[diuxXoefgGcsbp]"
)
LANGUAGE_RE = re.compile(r"^##\s*language\s+(.+?)\s*$")


@dataclass(frozen=True)
class CdEntry:
    msg_id: str
    text: str
    line: int
    min_len: int | None
    max_len: int | None


@dataclass(frozen=True)
class CtEntry:
    msg_id: str
    text: str
    line: int


def is_ignored_key(msg_id: str) -> bool:
    return msg_id.startswith("OBSOLETE") or msg_id.endswith("_LAST")


def parse_bounds(spec: str) -> tuple[int | None, int | None]:
    parts = spec.split("/")
    if len(parts) != 3:
        return None, None
    min_str, max_str = parts[1].strip(), parts[2].strip()
    min_len = int(min_str) if min_str.isdigit() else None
    max_len = int(max_str) if max_str.isdigit() else None
    return min_len, max_len


def amigalength(text: str) -> int:
    """Count decoded single-byte length (handling standard backslash escapes)."""
    length = 0
    i = 0
    while i < len(text):
        if text[i] == "\\" and i + 1 < len(text):
            i += 2
        else:
            i += 1
        length += 1
    return length


def parse_cd(path: Path) -> tuple[dict[str, CdEntry], list[str], list[str]]:
    entries: dict[str, CdEntry] = {}
    order: list[str] = []
    errors: list[str] = []
    lines = path.read_bytes().decode("latin-1").splitlines()
    i = 0
    while i < len(lines):
        line = lines[i]
        stripped = line.strip()
        if not stripped or stripped.startswith(";") or stripped.startswith("#"):
            i += 1
            continue
        match = CD_HEADER_RE.match(line)
        if not match:
            errors.append(f"{path.relative_to(REPO_ROOT)}:{i + 1}: malformed header line: {line!r}")
            i += 1
            continue
        msg_id, spec = match.group(1), match.group(2)
        header_line = i + 1
        min_len, max_len = parse_bounds(spec)
        body: list[str] = []
        i += 1
        while i < len(lines):
            if lines[i].startswith(";"):
                i += 1
                break
            body.append(lines[i])
            i += 1
        if msg_id in entries:
            errors.append(
                f"{path.relative_to(REPO_ROOT)}:{header_line}: duplicate message ID {msg_id}"
            )
            continue
        entries[msg_id] = CdEntry(msg_id, "\n".join(body), header_line, min_len, max_len)
        order.append(msg_id)
    return entries, order, errors


def parse_ct(path: Path) -> tuple[dict[str, CtEntry], str | None, list[str]]:
    entries: dict[str, CtEntry] = {}
    errors: list[str] = []
    language: str | None = None
    lines = path.read_bytes().decode("latin-1").splitlines()
    i = 0
    while i < len(lines):
        line = lines[i]
        stripped = line.strip()
        if not stripped or stripped.startswith(";"):
            i += 1
            continue
        if stripped.startswith("#"):
            lang_match = LANGUAGE_RE.match(stripped)
            if lang_match and language is None:
                language = lang_match.group(1)
            i += 1
            continue
        match = CT_HEADER_RE.match(line)
        if not match:
            errors.append(f"{path.relative_to(REPO_ROOT)}:{i + 1}: malformed header line: {line!r}")
            i += 1
            continue
        msg_id = match.group(1)
        header_line = i + 1
        body: list[str] = []
        i += 1
        while i < len(lines):
            if lines[i].startswith(";"):
                i += 1
                break
            body.append(lines[i])
            i += 1
        if msg_id in entries:
            errors.append(
                f"{path.relative_to(REPO_ROOT)}:{header_line}: duplicate message ID {msg_id}"
            )
            continue
        entries[msg_id] = CtEntry(msg_id, "\n".join(body), header_line)
    return entries, language, errors


def extract_placeholders(text: str) -> tuple[list[str], bool]:
    tokens = [m.group(0) for m in FORMAT_RE.finditer(text) if m.group(0) != "%%"]
    has_lone_percent = "%" in FORMAT_RE.sub("", text)
    return tokens, has_lone_percent


def load_descriptors(source_dir: Path) -> tuple[dict[str, tuple[Path, dict[str, CdEntry], list[str]]], list[str]]:
    descriptors: dict[str, tuple[Path, dict[str, CdEntry], list[str]]] = {}
    errors: list[str] = []
    for path in sorted(source_dir.rglob("*.cd")):
        stem = path.stem.lower()
        if stem in IGNORED_CD_STEMS:
            continue
        if stem in descriptors:
            prev_path = descriptors[stem][0]
            errors.append(
                f"duplicate descriptor {path.name}: {prev_path.relative_to(REPO_ROOT)} and {path.relative_to(REPO_ROOT)}"
            )
            continue
        entries, order, parse_errors = parse_cd(path)
        errors.extend(parse_errors)
        descriptors[stem] = (path, entries, order)
    return descriptors, errors


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Validate dopus5 .cd/.ct catalogs and report missing translations."
    )
    parser.add_argument(
        "--language",
        action="append",
        dest="languages",
        help="Check/report only the given language directory (repeatable).",
    )
    parser.add_argument(
        "--catalog",
        action="append",
        dest="catalogs",
        help="Check/report only the given catalog name without extension (repeatable).",
    )
    parser.add_argument(
        "--missing",
        action="store_true",
        help="List missing message IDs and their English .cd strings.",
    )
    parser.add_argument(
        "--fail-on-missing",
        action="store_true",
        help="Exit with status 1 if any translatable strings are missing.",
    )
    parser.add_argument(
        "--errors-only",
        action="store_true",
        help="Suppress the completeness summary table.",
    )
    args = parser.parse_args(argv)

    descriptors, errors = load_descriptors(SOURCE_DIR)
    if args.catalogs:
        wanted = {name.lower().removesuffix(".cd").removesuffix(".ct") for name in args.catalogs}
        descriptors = {k: v for k, v in descriptors.items() if k in wanted}
        for name in sorted(wanted - set(descriptors.keys())):
            errors.append(f"unknown catalog: {name}")

    all_languages = sorted(
        p.name
        for p in CATALOGS_DIR.iterdir()
        if p.is_dir() and p.name != "bin" and not p.name.startswith((".", "_"))
    )
    if args.languages:
        wanted_langs = set(args.languages)
        languages = [lang for lang in all_languages if lang in wanted_langs]
        for lang in sorted(wanted_langs - set(languages)):
            errors.append(f"unknown language directory: {lang}")
    else:
        languages = all_languages

    report_rows: list[tuple[str, int, int, int, int]] = []
    missing_details: list[tuple[str, Path, list[tuple[str, str]]]] = []
    total_missing_all = 0

    for lang in languages:
        lang_dir = CATALOGS_DIR / lang
        ct_paths = sorted(lang_dir.glob("*.ct"))
        ct_map = {p.stem.lower(): p for p in ct_paths}
        expected_language: str | None = None

        # Validate orphan .ct files only when not filtering catalogs
        if not args.catalogs:
            for stem, ct_path in sorted(ct_map.items()):
                if stem not in descriptors:
                    errors.append(
                        f"{ct_path.relative_to(REPO_ROOT)}: no matching .cd file under source/"
                    )

        lang_total = 0
        lang_missing = 0
        lang_missing_files = 0

        for stem in sorted(descriptors.keys()):
            cd_path, cd_entries, cd_order = descriptors[stem]
            translatable = [
                mid for mid in cd_order if not is_ignored_key(mid) and cd_entries[mid].text != ""
            ]
            lang_total += len(translatable)

            if stem not in ct_map:
                lang_missing_files += 1
                lang_missing += len(translatable)
                if args.missing:
                    missing_details.append(
                        (
                            lang,
                            cd_path,
                            [(mid, cd_entries[mid].text) for mid in translatable],
                        )
                    )
                continue

            ct_path = ct_map[stem]
            ct_entries, ct_lang, ct_errors = parse_ct(ct_path)
            errors.extend(ct_errors)

            if not ct_lang:
                errors.append(f"{ct_path.relative_to(REPO_ROOT)}: missing ## language directive")
            elif expected_language is None:
                expected_language = ct_lang
            elif ct_lang != expected_language:
                errors.append(
                    f"{ct_path.relative_to(REPO_ROOT)}: ## language {ct_lang!r} does not match "
                    f"{expected_language!r} used in other {lang} files"
                )

            rel_ct = ct_path.relative_to(REPO_ROOT)
            for mid, ct_entry in ct_entries.items():
                if mid not in cd_entries:
                    errors.append(
                        f"{rel_ct}:{ct_entry.line}: orphan message ID {mid} (not in {cd_path.name})"
                    )
                    continue
                cd_entry = cd_entries[mid]
                if cd_entry.text != "" and ct_entry.text == "":
                    errors.append(f"{rel_ct}:{ct_entry.line}: empty translation for {mid}")
                    continue

                cd_tokens, cd_lone = extract_placeholders(cd_entry.text)
                ct_tokens, ct_lone = extract_placeholders(ct_entry.text)
                if cd_lone:
                    errors.append(
                        f"{cd_path.relative_to(REPO_ROOT)}:{cd_entry.line}: "
                        f"unmatched '%' in {mid}: {cd_entry.text!r}"
                    )
                if ct_lone:
                    errors.append(
                        f"{rel_ct}:{ct_entry.line}: unmatched '%' in {mid}: {ct_entry.text!r}"
                    )
                if cd_tokens != ct_tokens:
                    errors.append(
                        f"{rel_ct}:{ct_entry.line}: placeholder mismatch in {mid}: "
                        f"expected {cd_tokens}, got {ct_tokens}"
                    )

                length = amigalength(ct_entry.text)
                if cd_entry.min_len is not None and length < cd_entry.min_len:
                    errors.append(
                        f"{rel_ct}:{ct_entry.line}: {mid} too short "
                        f"({length} < {cd_entry.min_len})"
                    )
                if cd_entry.max_len is not None and length > cd_entry.max_len:
                    errors.append(
                        f"{rel_ct}:{ct_entry.line}: {mid} too long "
                        f"({length} > {cd_entry.max_len})"
                    )

            missing_ids = [mid for mid in translatable if mid not in ct_entries]
            lang_missing += len(missing_ids)
            if args.missing and missing_ids:
                missing_details.append(
                    (lang, cd_path, [(mid, cd_entries[mid].text) for mid in missing_ids])
                )

        total_missing_all += lang_missing
        translated = lang_total - lang_missing
        report_rows.append((lang, lang_missing_files, translated, lang_total, lang_missing))

    if not args.errors_only and report_rows:
        print("Catalog completeness (excluding OBSOLETE* and *_LAST):")
        print(f"  {'Language':12s} {'Missing files':>13s} {'Translated':>12s} {'Missing':>8s} {'Done':>7s}")
        for lang, missing_files, translated, total, missing in report_rows:
            pct = (translated * 100.0 / total) if total else 100.0
            print(
                f"  {lang:12s} {missing_files:13d} {translated:6d}/{total:<5d} {missing:8d} {pct:6.1f}%"
            )

    if args.missing and missing_details:
        print()
        for lang, cd_path, items in missing_details:
            print(f"[{lang}] {cd_path.relative_to(REPO_ROOT)} ({len(items)} missing):")
            for mid, text in items:
                preview = text.replace("\n", "\\n")
                if len(preview) > 76:
                    preview = preview[:73] + "..."
                print(f"  {mid}: {preview!r}")

    if errors:
        print(f"\nErrors ({len(errors)}):", file=sys.stderr)
        for err in errors:
            print(f"  {err}", file=sys.stderr)
        return 1

    if args.fail_on_missing and total_missing_all > 0:
        print(
            f"\nMissing translations: {total_missing_all} (failing due to --fail-on-missing)",
            file=sys.stderr,
        )
        return 1

    if not args.errors_only:
        print("\nValidation passed (0 errors).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
