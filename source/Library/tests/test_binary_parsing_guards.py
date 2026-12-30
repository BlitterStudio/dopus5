#!/usr/bin/env python3
"""Regression guards for binary/config/media parsing hardening in dopus5.library."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[3]
LIB = ROOT / "source" / "Library"


def read_source(path):
    return path.read_text(encoding="latin-1")


def slice_between(source, start, end):
    start_at = source.index(start)
    end_at = source.index(end, start_at)
    return source[start_at:end_at]


class LibraryBinaryParsingGuardTests(unittest.TestCase):
    def test_iff_next_chunk_rejects_huge_sizes_and_checks_seeks(self):
        source = read_source(LIB / "iff.c")
        func = slice_between(source, "unsigned long LIBFUNC L_IFFNextChunk", "// Get current chunk ID")

        self.assertIn("if (foo[1] >= 0x7fffffffUL)", func)
        self.assertGreaterEqual(func.count("== -1)"), 3)
        self.assertLess(func.index("handle->iff_ChunkOK = 0;"), func.index("if (prev_ok)"))

    def test_iff_read_chunk_bytes_rejects_invalid_negative_size_and_null_handles(self):
        source = read_source(LIB / "iff.c")
        func = slice_between(source, "long LIBFUNC L_IFFReadChunkBytes", "// Get file handle")

        self.assertIn("if (!handle || !buffer || !handle->iff_ChunkOK || size < -1)", func)
        self.assertIn("if (handle->iff_ChunkPos >= handle->iff_ChunkSize)", func)
        self.assertIn("if (handle && handle->iff_ChunkOK)", source)

    def test_read_settings_uses_long_size_and_rejects_negative(self):
        source = read_source(LIB / "config_open.c")
        func = slice_between(source, "short LIBFUNC L_ReadSettings", "// Read a lister definition")

        self.assertIn("long size;", func)
        self.assertNotIn("short size;", func)
        self.assertIn("if (size < 0)", func)

    def test_open_button_bank_guards_strt_bpic_and_duplicate_btnw(self):
        source = read_source(LIB / "config_open.c")
        func = slice_between(source, "Cfg_ButtonBank *LIBFUNC L_OpenButtonBank", "// Read a button\n")

        self.assertIn("if (current_bank)\n\t\t\t\t\tbreak;", func)
        self.assertIn("if (!current_bank || current_bank->startmenu)", func)
        self.assertIn("sizeof(current_bank->backpic) - 1", func)
        self.assertIn("stccpy(current_bank->path, name, sizeof(current_bank->path));", func)

    def test_read_button_bounds_count_by_chunk_payload_not_fixed_cap(self):
        source = read_source(LIB / "config_open.c")
        func = slice_between(source, "Cfg_Button *LIBFUNC L_ReadButton", "static APTR open_button_image")

        self.assertIn("int max_entries = (button->button.flags & BUTNF_NEW_FORMAT) ? (handle.size / 2) : handle.size;", func)
        self.assertIn("if (count > max_entries)", func)
        self.assertNotIn("count > 256", func)

    def test_aros_raw_button_bank_avoids_chunk_size_overflow(self):
        source = read_source(LIB / "config_open.c")
        func = slice_between(source, "static Cfg_ButtonBank *aros_open_button_bank_raw", "// Read some filetype definitions")

        self.assertIn("if (chunk_size > (ULONG)file_size - offset)", func)
        self.assertNotIn("offset + chunk_size > (ULONG)file_size", func)
        self.assertIn("if (padded < chunk_size || padded > (ULONG)file_size - offset)", func)

    def test_read_config_short_shifts_by_8_unsigned(self):
        source = read_source(LIB / "config_open.c")
        func = slice_between(source, "short read_config_short(string_handle *handle)\n{", "void free_config_string")

        self.assertIn("((unsigned char)handle->pointer[0] << 8) | (unsigned char)handle->pointer[1]", func)
        self.assertNotIn("<< 16", func)

    def test_open_env_desk_and_path_validate_sizes_and_terminate(self):
        source = read_source(LIB / "config_open.c")
        desk = slice_between(source, "case ID_DESK:", "case ID_PATH:")
        path = slice_between(source, "case ID_PATH:", "case ID_SNDX:")

        self.assertIn("desksize < (long)sizeof(CFG_DESK) || desksize > 4096", desk)
        self.assertIn("offsetof(Cfg_Desktop, data) + desksize", desk)
        self.assertIn("offsetof(Cfg_Desktop, data) + 1", desk)
        self.assertIn("if (pathsize < 1 || pathsize >= 0x7fff0000L)", path)
        self.assertIn("((char *)(node + 1))[got] = 0;", path)

    def test_env_read_open_bank_terminates_path_and_skips_null_name(self):
        source = read_source(LIB / "config_open.c")
        func = slice_between(source, "void env_read_open_bank(APTR iff", "void env_read_open_lister(APTR iff")

        self.assertIn("memset(pad, 0, sizeof(pad));", func)
        self.assertIn("sizeof(path) - 1", func)
        self.assertIn("L_FreeMemH(node);", func)

    def test_read_ilbm_and_decode_bounds(self):
        source = read_source(LIB / "read_ilbm.c")
        read_fn = slice_between(source, "ILBMHandle *LIBFUNC L_ReadILBM", "// Free an ILBM image")
        decode_fn = slice_between(source, "static void decode_ilbm_bounded", "void LIBFUNC L_DecodeRLE")

        self.assertIn("chunksize > 0 && chunksize <= 32766", read_fn)
        self.assertIn("(flags & ILBMF_GET_PLANES) && ilbm->header.nPlanes <= 8", read_fn)
        self.assertIn("decode_ilbm_bounded((char *)body,", read_fn)
        self.assertIn("if (chunksize < table_bytes)", read_fn)
        self.assertIn("!IsListEmpty((struct List *)&ilbm->anim->frames)", read_fn)
        self.assertIn("unsigned long bufsize = 0;", decode_fn)
        self.assertIn("if (colour_planes > 8 && colour_planes != 24)\n\t\t\treturn;", decode_fn)
        self.assertGreaterEqual(decode_fn.count("if (dest_is_p96 || dest_is_cgx)"), 2)
        self.assertIn("copy > bpr - col", decode_fn)
        self.assertIn("src_end && src >= src_end", decode_fn)

    def test_images_limits_ilbm_and_icon_depth_to_8_and_frees_pen_lookup(self):
        source = read_source(LIB / "images.c")
        read_img = slice_between(source, "Image_Data *read_image", "static Image_Data *aros_try_image_path")
        remap_fn = slice_between(source, "BOOL LIBFUNC L_RemapImage", "void LIBFUNC L_FreeRemapImage")

        self.assertIn("ILBMF_NO_24BIT", read_img)
        self.assertIn("ilbm->header.nPlanes <= 8", read_img)
        self.assertIn("image->Depth <= 8", read_img)
        self.assertIn("image->depth > 8", remap_fn)
        self.assertRegex(remap_fn, r"if \(plane == colours\)\s*\{\s*// Unlock image\s*L_FreeSemaphore\(&image->lock\);\s*FreeVec\(pen_lookup\);")

    def test_render_image_allows_zero_source_depth_when_remapped(self):
        source = read_source(LIB / "images.c")
        render_fn = slice_between(source, "short LIBFUNC L_RenderImage", "void LIBFUNC L_GetImageAttrs")

        self.assertIn("image->depth < 0 || image->depth > 8", render_fn)
        self.assertNotIn("image->depth <= 0 || image->depth > 8", render_fn)
        self.assertGreaterEqual(render_fn.count("if (depth <= 0 || depth > 8)"), 2)

    def test_filetypes_guards_match_chars_seek_wrap_and_short_read(self):
        source = read_source(LIB / "filetypes.c")
        get_match = slice_between(source, "APTR LIBFUNC L_GetMatchHandle", "void LIBFUNC L_FreeMatchHandle")
        match_fn = slice_between(source, "BOOL LIBFUNC L_MatchFiletype", "BOOL filetype_match_chars")
        chars_fn = slice_between(source, "BOOL filetype_match_chars", "void parse_prot_string")

        self.assertIn("memset(longs, 0, sizeof(longs));", get_match)
        self.assertIn("== sizeof(ULONG) * 3)", get_match)
        self.assertIn("if (longs[1] >= 0x7fffffffUL)", match_fn)
        self.assertIn("if (L_SeekBuf(handle->file, (long)longs[1], OFFSET_CURRENT) == -1)", match_fn)
        self.assertIn("if (match_len < 3 || ((match_len - 1) & 1))", chars_fn)
        self.assertIn("if (match_len < 2 || ((match_len - 1) & 7))", chars_fn)
        self.assertIn("if (match_pos < match_len)\n\t\t\treturn 0;", chars_fn)
        self.assertGreaterEqual(chars_fn.count("check_pos < check_len"), 3)


if __name__ == "__main__":
    unittest.main()
