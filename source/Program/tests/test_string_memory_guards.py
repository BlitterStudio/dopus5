#!/usr/bin/env python3
"""Regression checks for Program and filetype string/memory safety fixes."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[3]
PROG = ROOT / "source" / "Program"
FILETYPE_C = ROOT / "source" / "Modules" / "filetype" / "filetype.c"


def read_source(path):
    return path.read_text(encoding="latin-1")


class ProgramStringAndMemoryTests(unittest.TestCase):
    def test_program_stccpy_guards_null_and_non_positive_size(self):
        source = read_source(PROG / "amiga.c")
        self.assertIn("if (!p || n <= 0)\n\t\treturn 0;", source)

    def test_filechange_terminates_all_copied_strings(self):
        source = read_source(PROG / "function_filechange.c")
        self.assertNotIn("strncpy(", source)
        self.assertIn("stccpy(fib->fib_FileName, name, sizeof(fib->fib_FileName));", source)
        self.assertIn("stccpy(change->fib->fib_Comment, (char *)tagdata, sizeof(change->fib->fib_Comment));", source)
        self.assertIn("stccpy(buf, buffer->buf_Path, sizeof(buf));", source)
        self.assertIn("stccpy(entry->de_Node.dn_Name, change->fib->fib_Comment, entry->de_NameLen);", source)
        self.assertIn("if (old_path_path && new_path_path && exp_path)", source)

    def test_lister_and_parse_use_bounded_stccpy(self):
        lister = read_source(PROG / "lister.c")
        self.assertIn("stccpy(device, path, sizeof(device));", lister)
        self.assertIn("stccpy(full_path, path, 512);", lister)

        parse = read_source(PROG / "function_parse.c")
        self.assertIn("if (str_pos + 2 < len && def_string[str_pos] == '[' && def_string[str_pos + 2] == ']')", parse)
        self.assertIn("stccpy(&buffer[buf_pos], handle->last_filename, 512 - buf_pos);", parse)

    def test_replace_uses_sized_buffers_and_empty_string_guard(self):
        source = read_source(PROG / "replace.c")
        self.assertIn("#define REPLACE_BUF_SIZE 1024", source)
        self.assertIn("#define REPLACE_BUF2_SIZE 512", source)
        self.assertIn("#define REPLACE_DATEBUF_SIZE 64", source)
        self.assertIn("#define REPLACE_VERBUF_SIZE 64", source)
        self.assertNotIn("lsprintf(", source)
        self.assertIn("if (len > 0 && buf[len - 1] == '\\n')", source)

    def test_text_routines_check_bounds_and_tabsize(self):
        source = read_source(PROG / "text.c")
        self.assertIn("start_fit = (fit + 1 < text_len) ? (fit + 1) : (text_len - 1);", source)
        self.assertIn("if (fit1 + 1 < text_len &&", source)
        self.assertEqual(source.count("if (pos == len || string[pos] == '\\t' || string[pos] == 0)"), 2)
        self.assertEqual(source.count("else if (tabsize > 0)"), 2)
        self.assertNotIn("atoi(&string[pos + 2])", source)

    def test_misc_helpers_enforce_buffer_limits(self):
        misc_h = read_source(PROG / "misc.h")
        misc_c = read_source(PROG / "misc.c")
        self.assertIn("BOOL strreplace(char *, char *, char *, BOOL, int);", misc_h)
        self.assertIn("void final_path(char *path, char *buf, short buf_size);", misc_h)
        self.assertIn("if (old_part_len == 0)\n\t\treturn 0;", misc_c)
        self.assertIn('static const char keys[] = "rwedrwed";', misc_c)
        self.assertIn("for (a = 0; a < 8 && buf[a]; a++)", misc_c)
        self.assertIn("if (!path || !(len = strlen(path)))\n\t\treturn 0;", misc_c)
        self.assertIn('if (StrCombine(buf, "PROGDIR:Modules/", name, sizeof(buf)))', misc_c)

    def test_pattern_eliza_and_filetype_paths_are_terminated(self):
        pattern = read_source(PROG / "pattern.c")
        self.assertIn("stccpy(name, data->data, 256);", pattern)
        self.assertIn("stccpy(buf, data->data, sizeof(buf));", pattern)
        self.assertIn("stccpy(buf + 64, data->data, sizeof(buf) - 64);", pattern)
        self.assertIn("ReadBufLine(file, buf + 64, sizeof(buf) - 64 - 1);", pattern)

        eliza = read_source(PROG / "eliza.c")
        self.assertIn("static void exchange_words(char *string, int buf_size,", eliza)
        self.assertIn("StrCombine(tail, \" \", tail_ptr, sizeof(tail));", eliza)

        filetype = read_source(FILETYPE_C)
        self.assertNotIn("strncpy(fti->fti_path, path, 256)", filetype)
        self.assertNotIn("strncpy(fti->fti_path, buffer, 256)", filetype)
        self.assertNotIn("strncpy(fti->fti_path, data->filereq->fr_Drawer, 256)", filetype)
        self.assertEqual(filetype.count("fti->fti_path[sizeof(fti->fti_path) - 1] = 0;"), 4)

    def test_buffer_memory_guards_present(self):
        buffers = read_source(PROG / "buffers.c")
        for tag in ("DE_NetworkInfo", "DE_Comment", "DE_DisplayString", "DE_Filetype", "DE_VersionInfo"):
            self.assertIn(f"tags->ti_Tag == {tag}", buffers)

        reselect = read_source(PROG / "buffers_reselect.c")
        self.assertIn("if (!lister || !(buffer = data->buffer) || lister->cur_buffer != buffer)", reselect)

        util = read_source(PROG / "buffers_util.c")
        self.assertGreaterEqual(util.count("AttemptSemaphore(&buffer->semaphore)"), 2)

        lister_proc = read_source(PROG / "lister_proc.c")
        self.assertIn("unlock_listlock(&GUI->buffer_list);\n\t\treturn 0;", lister_proc)

        key_press = read_source(PROG / "key_press.c")
        self.assertIn("ReadBufLine(in, line, sizeof(line) - 1)", key_press)


if __name__ == "__main__":
    unittest.main()
