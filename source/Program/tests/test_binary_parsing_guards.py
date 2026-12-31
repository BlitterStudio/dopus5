#!/usr/bin/env python3
"""Regression guards for binary/config parsing hardening in Program and Modules."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[3]


def read_source(relpath):
    return (ROOT / relpath).read_text(encoding="latin-1")


def slice_between(source, start, end):
    start_at = source.index(start)
    end_at = source.index(end, start_at)
    return source[start_at:end_at]


class ProgramBinaryParsingGuardTests(unittest.TestCase):
    def test_resident_version_scanner_checks_bounds_and_uses_be_offsets(self):
        source = read_source("source/Program/replace.c")
        func = slice_between(
            source,
            "static BOOL copy_scan_resident_version(char *name",
            "static BOOL copy_parse_version(char *buffer",
        )

        self.assertIn("short read_len = size;", func)
        self.assertIn("if (pos + 4 < read_len)", func)
        self.assertIn("if (pos >= 1 && pos + 24 < read_len)", func)
        self.assertNotIn("sizeof(struct Resident)", func)
        self.assertIn("id_offset < 0x7fffffffUL", func)
        self.assertIn("headerstart > 0", func)
        self.assertNotIn("id_offset > 0", func)

    def test_positions_and_cleanup_validate_chunk_sizes_and_terminate(self):
        for relpath in ("source/Program/position.c", "source/Modules/cleanup/cleanup.c"):
            source = read_source(relpath)
            self.assertIn("chunk_size < min_size || chunk_size >= 0x7fff0000L", source)
            self.assertIn("IFFReadChunkBytes(iff, (APTR)(entry + 1), chunk_size) != chunk_size", source)
            self.assertIn("((char *)(entry + 1))[chunk_size] = 0;", source)
            self.assertNotIn("id != ID_POSI && id != ID_LOUT && id != ID_ICON && id != ID_STRT", source)

    def test_position_lookup_and_fail_unlock_and_copy(self):
        source = read_source("source/Program/position.c")
        get_pos = slice_between(source, "position_rec *GetListerPosition", "position_rec *PositionUpdate")
        update = slice_between(source, "position_rec *PositionUpdate", "void PositionRemove")
        copy_fn = slice_between(source, "void CopyPositions", "void FreePositions")

        self.assertIn("pos = find_position(&GUI->positions.list, device);", get_pos)
        self.assertRegex(update, r"if \(flags & POSUPF_FAIL\)\s*\{\s*unlock_listlock\(&GUI->positions\);\s*return 0;\s*\}")
        self.assertIn("AllocMemH(memory, (ULONG)size + name_len + 1)", copy_fn)
        self.assertNotIn("size + 256", copy_fn)

    def test_buttons_request_file_allocates_full_file_slot(self):
        source = read_source("source/Program/buttons_io.c")
        func = slice_between(source, "int buttons_request_file", "// Callback to refresh task")

        self.assertIn("AllocVec(512, MEMF_CLEAR)", func)
        self.assertNotIn("AllocVec(300, MEMF_CLEAR)", func)
        self.assertIn("stccpy(path + 256, file, 256);", func)

    def test_environment_save_allocates_aros_desk_buffer_before_opening_the_file(self):
        source = read_source("source/Program/environment.c")
        setup = slice_between(source, "int environment_save(", "IFFOpen(name, MODE_NEWFILE, ID_EPUS)")
        desk = slice_between(source, "// Go through desktop list", "// Go through pathlist")

        self.assertIn("desk_be = AllocVec(desk_size, 0)", setup)
        self.assertNotIn("AllocVec", desk)
        self.assertNotIn("char buffer[64];", desk)

    def test_ftp_options_has_no_stray_semicolon(self):
        source = read_source("source/Modules/ftp/ftp_addrsupp.c")
        self.assertIn("if ((chunksize >= 0) && (chunksize < size) && (size - chunksize == 84))", source)
        self.assertNotIn("IFFReadChunkBytes(iff, (char *)conf, chunksize))))\n\t\t\t\t\t\t\t;", source)

    def test_palette_cmap_guards_negative_count(self):
        source = read_source("source/Modules/configopus/config_environment_palette.c")
        self.assertIn("num = (raw_size > 0) ? (short)(raw_size / (long)sizeof(ColorRegister)) : 0;", source)
        self.assertIn("if (num > 0 && IFFReadChunkBytes", source)


if __name__ == "__main__":
    unittest.main()
