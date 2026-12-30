#!/usr/bin/env python3
"""Unit tests for source/check_os3_stubs.py using synthetic HUNK binaries."""

import contextlib
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "source"))

import check_os3_stubs as checker  # noqa: E402


def be_long(value):
    return struct.pack(">I", value)


def be_word(value):
    return struct.pack(">H", value)


def build_hunk_exe(
    hunks,
    relocs=(),
    extra_sections=(),
    resident_names=(),
    mem_flags_hunks=(),
):
    """Build a synthetic big-endian Amiga HUNK executable.

    hunks: list of (kind, body_bytes_or_bss_longs)
    relocs: list of (hunk_index, kind, [(target_hunk, [offsets])])
    extra_sections: list of (hunk_index, raw_bytes_after_hunk)
    """
    out = bytearray(be_long(checker.HUNK_HEADER))
    for name in resident_names:
        padded = name.encode("ascii")
        if len(padded) % 4:
            padded += b"\0" * (4 - len(padded) % 4)
        out += be_long(len(padded) // 4) + padded
    out += be_long(0)  # terminate resident list
    out += be_long(len(hunks))  # table size
    out += be_long(0)  # first hunk
    out += be_long(len(hunks) - 1)  # last hunk
    for idx, (kind, payload) in enumerate(hunks):
        if kind == checker.HUNK_BSS:
            size_longs = payload
        else:
            assert len(payload) % 4 == 0
            size_longs = len(payload) // 4
        if idx in mem_flags_hunks:
            out += be_long((3 << 30) | size_longs)
            out += be_long(0x00000002)  # MEMF_CHIP extra flag
        else:
            out += be_long(size_longs)

    reloc_map = {}
    for hunk_idx, rkind, entries in relocs:
        reloc_map.setdefault(hunk_idx, []).append((rkind, entries))
    extra_map = {}
    for hunk_idx, raw in extra_sections:
        extra_map.setdefault(hunk_idx, []).append(raw)

    for idx, (kind, payload) in enumerate(hunks):
        out += be_long(kind)
        if kind == checker.HUNK_BSS:
            out += be_long(payload)
        else:
            out += be_long(len(payload) // 4)
            out += payload

        for rkind, entries in reloc_map.get(idx, ()):
            out += be_long(rkind)
            if rkind == checker.HUNK_RELOC32:
                for target, offsets in entries:
                    out += be_long(len(offsets)) + be_long(target)
                    for off in offsets:
                        out += be_long(off)
                out += be_long(0)
            elif rkind in (checker.HUNK_RELOC32SHORT, checker.HUNK_DREL32):
                start = len(out)
                for target, offsets in entries:
                    out += be_word(len(offsets)) + be_word(target)
                    for off in offsets:
                        out += be_word(off)
                out += be_word(0)
                if (len(out) - start) % 4:
                    out += be_word(0)
            else:
                raise ValueError(f"unsupported reloc kind {rkind:#x}")

        for raw in extra_map.get(idx, ()):
            out += raw

        out += be_long(checker.HUNK_END)

    return bytes(out)


def stub_code(imm_long=0):
    # `move.l <abs>.l,a6` (0x2c79) followed by 32-bit placeholder + padding
    return checker.MOVE_L_ABS_A6 + be_long(imm_long) + b"\x4e\x75"  # rts


class CheckOs3StubsTests(unittest.TestCase):
    def test_non_hunk_file_returns_none(self):
        self.assertIsNone(checker.read_hunks(b"\x7fELF\x02\x01\x01\x00"))
        self.assertIsNone(checker.read_hunks(b""))
        self.assertIsNone(checker.read_hunks(b"\x00\x00"))

    def test_valid_data_and_bss_reloc32_stubs_pass(self):
        exe = build_hunk_exe(
            hunks=[
                (checker.HUNK_CODE, stub_code(0) + stub_code(4)),
                (checker.HUNK_DATA, b"\0" * 8),
                (checker.HUNK_BSS, 2),
            ],
            relocs=[
                (0, checker.HUNK_RELOC32, [(1, [2]), (2, [10])]),
            ],
        )
        hunks, relocs = checker.read_hunks(exe)
        self.assertEqual(checker.broken_stubs(hunks, relocs), (2, 0))

    def test_broken_reloc32_against_code_offset_zero_fails(self):
        exe = build_hunk_exe(
            hunks=[
                (checker.HUNK_CODE, stub_code(0)),
                (checker.HUNK_DATA, b"\0" * 4),
            ],
            relocs=[
                (0, checker.HUNK_RELOC32, [(0, [2])]),
            ],
        )
        hunks, relocs = checker.read_hunks(exe)
        self.assertEqual(checker.broken_stubs(hunks, relocs), (1, 1))

    def test_code_reloc_with_nonzero_offset_is_not_flagged(self):
        exe = build_hunk_exe(
            hunks=[
                (checker.HUNK_CODE, stub_code(0x10)),
            ],
            relocs=[
                (0, checker.HUNK_RELOC32, [(0, [2])]),
            ],
        )
        hunks, relocs = checker.read_hunks(exe)
        self.assertEqual(checker.broken_stubs(hunks, relocs), (1, 0))

    def test_reloc32short_and_drel32_and_odd_word_padding(self):
        for rkind in (checker.HUNK_RELOC32SHORT, checker.HUNK_DREL32):
            exe = build_hunk_exe(
                hunks=[
                    (checker.HUNK_CODE, stub_code(0)),
                    (checker.HUNK_DATA, b"\0" * 4),
                ],
                relocs=[
                    # 1 count + 1 target + 1 offset + 1 terminator = 4 words (even)
                    (0, rkind, [(0, [2])]),
                ],
            )
            hunks, relocs = checker.read_hunks(exe)
            self.assertEqual(checker.broken_stubs(hunks, relocs), (1, 1))

            # 2 offsets => 1+1+2+1 = 5 words (odd, exercises 2-byte alignment pad)
            exe_odd = build_hunk_exe(
                hunks=[
                    (checker.HUNK_CODE, stub_code(0) + stub_code(0)),
                    (checker.HUNK_DATA, b"\0" * 4),
                ],
                relocs=[
                    (0, rkind, [(1, [2, 10])]),
                ],
            )
            hunks, relocs = checker.read_hunks(exe_odd)
            self.assertEqual(checker.broken_stubs(hunks, relocs), (2, 0))

    def test_symbol_debug_resident_names_and_extra_mem_flags(self):
        # HUNK_SYMBOL with top byte symbol type = 0x01 and name "test" (1 long)
        sym = be_long(checker.HUNK_SYMBOL) + be_long(0x01000001) + b"test" + be_long(0x4) + be_long(0)
        # HUNK_DEBUG with 2 longs of debug payload
        dbg = be_long(checker.HUNK_DEBUG) + be_long(2) + b"ABCDEFGH"
        exe = build_hunk_exe(
            hunks=[
                (checker.HUNK_CODE, stub_code(0)),
                (checker.HUNK_DATA, b"\0" * 4),
            ],
            relocs=[
                (0, checker.HUNK_RELOC32, [(1, [2])]),
            ],
            extra_sections=[
                (0, sym + dbg),
            ],
            resident_names=["dos.library"],
            mem_flags_hunks=[0],
        )
        hunks, relocs = checker.read_hunks(exe)
        self.assertEqual(checker.broken_stubs(hunks, relocs), (1, 0))

    def test_unknown_hunk_type_raises_value_error(self):
        bad = be_long(checker.HUNK_HEADER) + be_long(0) + be_long(1) + be_long(0) + be_long(0) + be_long(0)
        bad += be_long(0x3FF)
        with self.assertRaises(ValueError):
            checker.read_hunks(bad)

    def test_main_cli_exit_codes_for_dir_ok_broken_and_empty(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            ok_exe = tmp_path / "good"
            bad_exe = tmp_path / "broken"
            text_file = tmp_path / "readme.txt"
            ok_exe.write_bytes(
                build_hunk_exe(
                    [(checker.HUNK_CODE, stub_code(0)), (checker.HUNK_DATA, b"\0" * 4)],
                    relocs=[(0, checker.HUNK_RELOC32, [(1, [2])])],
                )
            )
            bad_exe.write_bytes(
                build_hunk_exe(
                    [(checker.HUNK_CODE, stub_code(0))],
                    relocs=[(0, checker.HUNK_RELOC32, [(0, [2])])],
                )
            )
            text_file.write_bytes(b"not an executable")

            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                self.assertEqual(checker.main([str(ok_exe)]), 0)
            self.assertIn(": ok", buf.getvalue())

            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                self.assertEqual(checker.main([str(tmp_path)]), 1)
            self.assertIn("1 of 1 library base loads relocated against code", buf.getvalue())

            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual(checker.main([str(text_file)]), 1)
            self.assertIn("no HUNK executables found", err.getvalue())

            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual(checker.main([]), 2)


if __name__ == "__main__":
    unittest.main()
