#!/usr/bin/env python3
"""Regression guards for critical/high ARexx safety fixes."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[3]
PROG = ROOT / "source" / "Program"


def read_source(rel_path):
    return (PROG / rel_path).read_text(encoding="latin-1")


class RexxCriticalSafetyTests(unittest.TestCase):
    def test_set_appicon_unlocks_list_on_all_paths(self):
        source = read_source("rexx_apps.c")
        start = source.index("long rexx_set_appicon(")
        end = source.index("// Remap rexx icons", start)
        func = source[start:end]

        self.assertEqual(func.count("lock_listlock(&GUI->rexx_apps, TRUE);"), 1)
        self.assertEqual(func.count("unlock_listlock(&GUI->rexx_apps);"), 2)
        self.assertIn("unlock_listlock(&GUI->rexx_apps);\n\t\treturn RXERR_INVALID_HANDLE;", func)
        self.assertIn("unlock_listlock(&GUI->rexx_apps);\n\treturn ret;", func)

    def test_add_appicon_clamps_menu_count(self):
        source = read_source("rexx_apps.c")
        start = source.index("IPTR rexx_add_appicon(")
        end = source.index("// Remove an AppIcon", start)
        func = source[start:end]

        self.assertIn("if (menu_count < 0)\n\t\tmenu_count = 0;", func)
        self.assertIn("else if (menu_count > 1024)\n\t\tmenu_count = 1024;", func)
        self.assertLess(func.index("if (menu_count < 0)"), func.index("count = 7 + menu_count;"))

    def test_send_msg_returns_without_tracking_when_rexx_port_missing(self):
        source = read_source("rexx_proc.c")
        start = source.index("BOOL rexx_send_msg(")
        end = source.index("// Send a RxMsg supplied by another task", start)
        func = source[start:end]

        self.assertIn("if (!rexx)\n\t{\n\t\tFreeRexxMsgEx(msg);\n\t\treturn 0;\n\t}", func)

    def test_reload_file_copies_new_popup_menu_node(self):
        source = read_source("rexx_files.c")
        start = source.index("short rexx_lister_reload_file(")
        func = source[start:]

        self.assertIn("AddTail((struct List *)menu, nodecopy);", func)
        self.assertNotIn("AddTail((struct List *)menu, node);", func)

    def test_lister_set_path_uses_bounded_stccpy(self):
        source = read_source("rexx_lister.c")
        self.assertIn("stccpy(lister->cur_buffer->buf_Path, args, sizeof(lister->cur_buffer->buf_Path));", source)
        self.assertIn(
            "stccpy(lister->cur_buffer->buf_ExpandedPath, args, sizeof(lister->cur_buffer->buf_ExpandedPath));",
            source,
        )
        self.assertIn("stccpy(lister->cur_buffer->buf_ObjectName, FilePart(args), 256);", source)
        self.assertNotIn("strcpy(lister->cur_buffer->buf_Path, args);", source)
        self.assertNotIn("strcpy(lister->cur_buffer->buf_ExpandedPath, args);", source)
        self.assertNotIn("strcpy(lister->cur_buffer->buf_ObjectName, FilePart(args));", source)

    def test_lister_copy_waits_without_holding_lister_list_lock(self):
        source = read_source("rexx_lister.c")
        start = source.index("case RXCMD_COPY:")
        end = source.index("case RXCMD_ICONIFY:", start)
        block = source[start:end]

        self.assertIn("if (dest_lister == lister)\n\t\t\t\tbreak;", block)
        self.assertIn("copy_reply->mp_Node.ln_Pri = PORT_ASYNC_MAGIC;", block)
        self.assertIn(
            "IPC_Command(dest_lister->ipc, LISTER_COPY_BUFFER, 0, lister->cur_buffer, 0, copy_reply)",
            block,
        )
        self.assertIn("unlock_listlock(&GUI->lister_list);", block)
        self.assertIn("WaitPort(copy_reply);", block)
        self.assertLess(block.index("unlock_listlock(&GUI->lister_list);"), block.index("WaitPort(copy_reply);"))
        self.assertIn("if (reply_msg->command == IPC_ABORT)", block)
        self.assertNotIn("REPLY_NO_PORT", block)
        self.assertNotIn("buffer_lock(lister->cur_buffer, FALSE);", block)

    def test_lister_requester_does_not_pass_raw_lister_window(self):
        source = read_source("rexx_lister.c")
        start = source.index("case RXCMD_GETSTRING:")
        end = source.index("case RXCMD_FREECACHES:", start)
        block = source[start:end]

        self.assertIn("req->window = 0;", block)
        self.assertNotIn("req->window = lister->window;", block)

    def test_lister_new_toolbar_uses_bounded_stccpy(self):
        source = read_source("lister_toolbar.c")
        self.assertIn("stccpy(lister->toolbar_path, name, sizeof(lister->toolbar_path));", source)
        self.assertNotIn("strcpy(lister->toolbar_path, name);", source)

    def test_theme_expand_path_is_bounded(self):
        source = read_source("rexx_dopus.c")
        start = source.index("void theme_expand_path(")
        func = source[start:]

        self.assertIn("void theme_expand_path(char *buf, short bufsize)", func)
        self.assertIn("stccpy(temp, buf + 9, sizeof(temp));", func)
        self.assertIn("DevNameFromLockDopus(lock, buf, bufsize);", func)
        self.assertIn("AddPart(buf, \"\", bufsize);", func)
        self.assertIn("stccpy(buf + len, temp, bufsize - len);", func)
        self.assertNotIn("strcat(buf, temp);", func)
        self.assertIn("theme_expand_path(buf, sizeof(buf));", source)
        self.assertIn("theme_expand_path(temp.dse_Sound, sizeof(temp.dse_Sound));", source)

    def test_buffer_copy_guards_null_and_self_copy(self):
        source = read_source("buffers_util.c")
        start = source.index("void buffer_copy(")
        end = source.index("void buffers_clear(", start)
        func = source[start:end]

        self.assertIn("if (!source || !dest || source == dest)\n\t\treturn;", func)


if __name__ == "__main__":
    unittest.main()
