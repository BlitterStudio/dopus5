#!/usr/bin/env python3
"""Regression guards for medium-severity ARexx safety fixes."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[3]
PROG = ROOT / "source" / "Program"
LIB = ROOT / "source" / "Library"


def read_prog(rel_path):
    return (PROG / rel_path).read_text(encoding="latin-1")


def read_lib(rel_path):
    return (LIB / rel_path).read_text(encoding="latin-1")


class RexxMediumSafetyTests(unittest.TestCase):
    def test_lister_stem_var_parser_handles_trailing_spaces_and_reserves_dot(self):
        source = read_prog("rexx_lister.c")
        start = source.index("BOOL rexx_lister_cmd(")
        end = source.index("// Lister handle null?", start)
        block = source[start:end]

        self.assertIn("while (id > 0 && isspace((unsigned char)args[id - 1]))", block)
        self.assertIn("if (!rexx_parse_word(&ptr, varname, sizeof(varname) - (var_flag == RETURN_STEM)))", block)
        self.assertIn("var_flag = RETURN_RESULT;", block)

    def test_add_file_stem_reserves_space_for_dot(self):
        source = read_prog("rexx_files.c")
        start = source.index("short rexx_lister_add_file(")
        end = source.index("// Get name", start)
        block = source[start:end]

        self.assertIn("rexx_parse_word(&args, stem, sizeof(stem) - 1);", block)
        self.assertNotIn("rexx_parse_word(&args, stem, 30);", block)

    def test_rexx_set_and_get_var_are_bounded_and_guard_empty_stem(self):
        source = read_prog("rexx_util.c")
        self.assertIn("if (!msg || !stem)\n\t\treturn;", source)
        self.assertIn("if (stem_len > 0 && stem[stem_len - 1] == '.')", source)
        self.assertIn('snprintf(buf, sizeof(buf), "%s%s", stem, name);', source)
        self.assertIn('snprintf(buf, sizeof(buf), "%s.%s", stem, name);', source)
        self.assertNotIn("lsprintf(buf, (stem[strlen(stem) - 1]", source)
        self.assertNotIn('lsprintf(buf, "%s%s", stem, name);', source)
        self.assertIn("if (!msg || !stem || !name || !buffer || size <= 0)", source)

    def test_set_rexx_var_ex_validates_length_and_uses_copymem(self):
        source = read_lib("rexx.c")
        start = source.index("long LIBFUNC L_SetRexxVarEx(")
        end = source.index("long LIBFUNC L_GetRexxVarEx(", start)
        func = source[start:end]

        self.assertIn("ULONG namelen;", func)
        self.assertIn("if (!msg || !varname || length < -1)", func)
        self.assertIn("CopyMem(varname, var->rs_Node.ln_Name, namelen);", func)
        self.assertIn("CopyMem(value, var->rs_Value, length);", func)
        self.assertIn("var->rs_Value[length] = '\\0';", func)
        self.assertNotIn("strcpy(var->rs_Value, value);", func)

    def test_build_rexx_msg_ex_guards_null_excludes_nul_and_sets_argcount(self):
        source = read_lib("rexx.c")
        start = source.index("struct RexxMsg *LIBFUNC L_BuildRexxMsgEx(")
        func = source[start:]

        self.assertIn("if (tag->ti_Data)", func)
        self.assertIn("CreateArgstring((CONST_STRPTR)tag->ti_Data, arglen)", func)
        self.assertNotIn("strlen((char *)tag->ti_Data) + 1", func)
        self.assertIn("msg->rm_Action = (msg->rm_Action & ~RXARGMASK) | (max_arg + 1);", func)

    def test_rexx_proc_guards_null_arg0_and_preserves_rc_on_error(self):
        source = read_prog("rexx_proc.c")
        self.assertIn("if (!(commandptr = (char *)msg->rm_Args[0]))\n\t\treturn 0;", source)
        self.assertIn(
            "if (!rc && result && msg->rm_Action & RXFF_RESULT && msg->rm_Node.mn_ReplyPort)",
            source,
        )
        self.assertNotIn("if (result && (!rc || result[0])", source)

    def test_rexx_handler_guards_null_and_balances_permit(self):
        source = read_prog("rexx_handler.c")
        self.assertIn("if (!handler || !*handler || !RexxSysBase)\n\t\treturn 0;", source)
        self.assertEqual(source.count("Forbid();"), source.count("Permit();"))

    def test_rexx_requester_clamps_maxlen(self):
        source = read_prog("misc_proc.c")
        start = source.index("case REXX_REQUESTER:")
        end = source.index("case DELETE_TEMP_FILES:", start)
        block = source[start:end]

        self.assertIn("if (parsed_len < 1)\n\t\t\t\t\t\t\tparsed_len = 80;", block)
        self.assertIn("else if (parsed_len > 4096)\n\t\t\t\t\t\t\tparsed_len = 4096;", block)

    def test_arexx_script_launchers_use_rexx_format_iptr_and_snprintf(self):
        fi = read_prog("function_internal.c")
        self.assertIn("rexx_format_iptr(src_buf, (IPTR)((source_n) ? source_n->lister : 0));", fi)
        self.assertIn("rexx_format_iptr(dst_buf, (IPTR)((dest_n) ? dest_n->lister : 0));", fi)
        self.assertIn("snprintf(buffer,", fi)

        fs = read_prog("file_select.c")
        self.assertIn("rexx_format_iptr(lister_buf, (IPTR)lister);", fs)
        self.assertIn("snprintf(lister->work_buffer + 512,", fs)

        bp = read_prog("backdrop_popup.c")
        self.assertIn("rexx_format_iptr(lister_buf, (IPTR)info->lister);", bp)
        self.assertIn("snprintf(rexxcmd,", bp)

    def test_run_script_sound_command_rejects_quotes_and_uses_snprintf(self):
        source = read_prog("scripts.c")
        self.assertIn("if (!strchr(ptr, '\"'))", source)
        self.assertIn('snprintf(command, sizeof(command), "play \\"%s\\" quiet vol %ld", ptr, (long)vol);', source)


if __name__ == "__main__":
    unittest.main()
