#!/usr/bin/env python3
"""Regression checks for Library string, requester, and memory safety fixes."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[3]
LIB = ROOT / "source" / "Library"


def read_source(name):
    return (LIB / name).read_text(encoding="latin-1")


def slice_between(source, start, end=None):
    start_at = source.index(start)
    if end is None:
        return source[start_at:]
    end_at = source.index(end, start_at)
    return source[start_at:end_at]


class LibraryStringAndMemoryTests(unittest.TestCase):
    def test_stccpy_guards_null_and_non_positive_size(self):
        source = read_source("amiga.c")
        self.assertIn("if (!p || n <= 0)\n\t\treturn 0;", source)

    def test_64bit_helpers_are_bounded(self):
        source = read_source("64bit.c")

        itoa = slice_between(source, "void LIBFUNC L_ItoaU64", "void LIBFUNC L_DivideToString64")
        self.assertIn("if (!str || str_size <= 0)\n\t\treturn;", itoa)
        self.assertIn("if (s <= str)\n\t\t\tbreak;", itoa)
        self.assertNotIn("for (pos = 0; pos < str_size; pos++)", itoa)

        div_fn = slice_between(source, "void LIBFUNC L_DivideToString64", "void LIBFUNC L_BytesToString64")
        self.assertIn("if (!string || str_size <= 0)\n\t\treturn;", div_fn)
        self.assertIn('stccpy(string, "0", str_size);', div_fn)

        bytes_fn = slice_between(source, "void LIBFUNC L_BytesToString64", "BOOL LIBFUNC L_ExamineLock64")
        self.assertIn("if (!string || str_size <= 0)\n\t\treturn;", bytes_fn)
        self.assertNotIn("strncpy(", bytes_fn)
        self.assertNotIn("strncat(", bytes_fn)
        self.assertIn("L_StrConcat(string,", bytes_fn)

    def test_strcombine_and_strconcat_guard_limits_and_overflow(self):
        source = read_source("strings.c")

        combine = slice_between(source, "BOOL LIBFUNC L_StrCombine", "BOOL LIBFUNC L_StrConcat")
        self.assertIn("if (!buf || lim <= 0)\n\t\treturn 0;", combine)

        concat = slice_between(source, "BOOL LIBFUNC L_StrConcat", "ULONG LIBFUNC L_Atoh")
        self.assertIn("if (!buf || lim <= 0)\n\t\treturn 0;", concat)
        self.assertIn("if (b > lim)", concat)
        self.assertIn("if (a < lim - b)", concat)
        self.assertNotIn("if (a + b < lim)", concat)

    def test_btocstr_guards_null_and_non_positive_len(self):
        source = read_source("functions.c")
        fn = slice_between(source, "void LIBFUNC L_BtoCStr", "ULONG LIBFUNC L_DivideU")

        self.assertIn("if (!cstr || len <= 0)\n\t\treturn;", fn)
        self.assertIn("if (!bstr)\n\t{\n\t\t*cstr = 0;\n\t\treturn;\n\t}", fn)
        self.assertIn("if (size < length)\n\t\tlength = size;", fn)

    def test_dates_avoid_unbounded_copies_and_null_rawfmt(self):
        source = read_source("dates.c")

        parse_fn = slice_between(source, "char *LIBFUNC L_ParseDateStrings", "BOOL LIBFUNC L_DateFromStrings")
        self.assertIn("if (!string)", parse_fn)
        self.assertIn("stccpy(work_buffer, string, sizeof(work_buffer));", parse_fn)
        self.assertIn("end_ptr = string ? &string[str_pos] : 0;", parse_fn)

        from_fn = slice_between(source, "BOOL LIBFUNC L_DateFromStringsNew")
        self.assertIn("if (!date || !time || !ds)\n\t\treturn 0;", from_fn)
        self.assertIn("stccpy(temptime, time, sizeof(temptime));", from_fn)
        self.assertIn("if ((colon = strchr(temptime, ':')))", from_fn)
        self.assertNotIn("strchr(time, ':')", from_fn)

    def test_string_hook_secure_paste_and_history_safety(self):
        source = read_source("string_hook.c")

        get_sec = slice_between(source, "char *LIBFUNC L_GetSecureString", "ULONG ASM string_edit_hook")
        self.assertIn("if (!gadget || !gadget->SpecialInfo)\n\t\treturn 0;", get_sec)
        self.assertIn("else if (num_chars >= max_len)\n\t\t\tnum_chars = max_len - 1;", get_sec)

        hook = slice_between(source, "ULONG ASM string_edit_hook")
        self.assertIn("src = (hook->flags & OBJECTF_SECURE) ? (work->PrevBuffer + max_len) :", hook)
        self.assertIn("stccpy(ptr, work->WorkBuffer, len);", hook)
        self.assertIn("if (work->NumChars >= 0)\n\t\t\t\t\t\tptr[work->NumChars] = 0;", hook)
        self.assertIn("stccpy(work->WorkBuffer, node->node.ln_Name, work->StringInfo->MaxChars);", hook)
        self.assertNotIn("strcpy(ptr, work->WorkBuffer);", hook)
        self.assertNotIn("strcpy(work->WorkBuffer, node->node.ln_Name);", hook)

    def test_simplerequest_fits_gadgets_across_fallback_fonts(self):
        source = read_source("simplerequest.c")
        build = slice_between(source, "BOOL simple_build", "data->req_dims.char_dim.Height")
        open_fn = slice_between(source, "BOOL _simplereq_open", "void _simplereq_close")

        self.assertIn("for (font_try = 0; font_try < 3; font_try++)", build)
        loop = slice_between(build, "for (font_try = 0; font_try < 3; font_try++)", "// Save font to use")
        self.assertIn("data->max_gadget_width = 0;", loop)
        self.assertIn("if (data->max_text_width <= text_limit && gad_total <= max_inner_w)", loop)
        self.assertIn("data->button_rows = rows;", build)
        self.assertIn("if (data->req_dims.fine_dim.Width > max_inner_w + 10)", build)
        self.assertIn("if (rows > data->button_rows)", open_fn)
        self.assertIn("total_gad_w + ((data->gadget_count - 1) * GAD_X_SPACE) <= data->max_text_width + 4", open_fn)
        self.assertIn("space = (data->max_text_width + 4 - total_gad_w) / (data->gadget_count - 1);", open_fn)
        self.assertIn("data->objects[object].char_dims.Top = POS_RIGHT_JUSTIFY - (rows - 1 - r);", open_fn)
        self.assertIn("data->objects[object].fine_dims.Top = -3 - ((rows - 1 - r) * 8);", open_fn)
        self.assertIn("short extra_rows = (data->button_rows > 1) ? (data->button_rows - 1) : 0;", source)
        check_block = slice_between(source, "CHECKBOX_KIND;", "// Build gadgets data")
        self.assertIn("data->objects[object].char_dims.Top = POS_RIGHT_JUSTIFY;", check_block)
        self.assertIn("data->objects[object].fine_dims.Top = -4;", check_block)
        self.assertNotIn("extra_rows", check_block)

    def test_memory_and_list_management_guards(self):
        mem = read_source("memory.c")
        self.assertIn("if (puddle_size > 0 && thresh_size > 0)", mem)
        self.assertIn("if (aligned < size || aligned > (ULONG)-1 - 2 * sizeof(IPTR))", mem)
        self.assertIn("if (size > (ULONG)-1 - sizeof(struct MinNode))", mem)
        self.assertIn("handle->check_val = 0;", mem)

        lm = read_source("list_management.c")
        self.assertIn("ULONG mem_flags = (flags & LISTF_LOCK) ? (MEMF_CLEAR | MEMF_PUBLIC) : MEMF_CLEAR;", lm)
        self.assertIn("if (flags & REMLIST_SAVELIST)\n\t\tL_LockAttList(list, TRUE);", lm)
        self.assertIn("if (node->node.ln_Name && stricmp(name, node->node.ln_Name) == 0)", lm)
        self.assertIn("if (!list || !name)\n\t\treturn -1;", lm)


if __name__ == "__main__":
    unittest.main()
