#!/usr/bin/env python3
"""Regression checks for Program deadlock, lock-leak, and race fixes."""

import re
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[3]
PROG = ROOT / "source" / "Program"


def read_source(name):
    return (PROG / name).read_text(encoding="latin-1")


def strip_comments(source):
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    return re.sub(r"//[^\n]*", "", source)


def slice_between(source, start, end=None):
    start_at = source.index(start)
    if end is None:
        return source[start_at:]
    end_at = source.index(end, start_at)
    return source[start_at:end_at]


class ProgramConcurrencyGuardTests(unittest.TestCase):
    def test_backdrop_scroll_and_slider_keep_canonical_order_and_atomic_update(self):
        backdrop = read_source("backdrop.c")

        scroll = strip_comments(slice_between(backdrop, "void backdrop_scroll(", "void backdrop_pos_slider("))
        self.assertLess(scroll.index("FreeSemaphore(&info->window_lock);"), scroll.index("backdrop_pos_slider("))

        pos_slider = strip_comments(slice_between(backdrop, "void backdrop_pos_slider(", "BPTR backdrop_icon_lock("))
        self.assertLess(
            pos_slider.index("lock_listlock(&info->objects, 0);"),
            pos_slider.index("GetSemaphore(&info->window_lock, SEMF_EXCLUSIVE, 0);"),
        )
        self.assertIn("backdrop_scroll_objects_locked(info,", pos_slider)
        self.assertIn("backdrop_show_objects_locked(info, BDSF_CLEAR);", pos_slider)
        self.assertLess(
            pos_slider.index("FreeSemaphore(&info->window_lock);"),
            pos_slider.index("unlock_listlock(&info->objects);"),
        )
        self.assertLess(
            pos_slider.index("unlock_listlock(&info->objects);"),
            pos_slider.index("backdrop_finish_scroll_damage(info, damage_window);"),
        )

    def test_backdrop_render_uses_canonical_lock_order_and_recalcs_unlocked(self):
        render = read_source("backdrop_render.c")

        scroll_locked = strip_comments(
            slice_between(render, "struct Window *backdrop_scroll_objects_locked(", "void backdrop_finish_scroll_damage(")
        )
        self.assertIn("backdrop_show_objects_locked(info, BDSF_NO_CLIP);", scroll_locked)
        self.assertNotIn("backdrop_show_objects(info, BDSF_NO_CLIP);", scroll_locked)
        self.assertNotIn("lister_refresh_callback(", scroll_locked)
        self.assertNotIn("backdrop_idcmp(", scroll_locked)

        scroll_obj = strip_comments(
            slice_between(render, "void backdrop_scroll_objects(", "BOOL backdrop_show_objects_locked(")
        )
        self.assertLess(
            scroll_obj.index("lock_listlock(&info->objects, 0);"),
            scroll_obj.index("GetSemaphore(&info->window_lock, SEMF_EXCLUSIVE, 0);"),
        )
        self.assertLess(
            scroll_obj.index("FreeSemaphore(&info->window_lock);"),
            scroll_obj.index("unlock_listlock(&info->objects);"),
        )
        self.assertLess(
            scroll_obj.index("unlock_listlock(&info->objects);"),
            scroll_obj.index("backdrop_finish_scroll_damage(info, damage_window);"),
        )

        show_locked = slice_between(render, "BOOL backdrop_show_objects_locked(", "void backdrop_show_objects(")
        self.assertNotIn("backdrop_calc_virtual(info);", show_locked)

        show_obj = slice_between(render, "void backdrop_show_objects(", "void backdrop_render_object(")
        self.assertLess(show_obj.index("unlock_listlock(&info->objects);"), show_obj.index("backdrop_calc_virtual(info);"))

    def test_erased_icon_is_removed_and_unlocked_before_recalc(self):
        render = read_source("backdrop_render.c")
        erase = strip_comments(slice_between(render, "void backdrop_erase_icon(", "void backdrop_draw_icon_ghost("))
        self.assertNotIn("backdrop_calc_virtual(", erase)

        notify = strip_comments(slice_between(read_source("backdrop_notify.c"), "BOOL backdrop_check_notify("))
        recalc = notify.index("backdrop_calc_virtual(info);")
        self.assertLess(notify.index("backdrop_remove_object(info, object);"), recalc)
        self.assertLess(notify.rindex("unlock_listlock(&info->objects);"), recalc)

    def test_scroll_area_is_not_recalculated_with_the_icon_list_locked(self):
        lock = re.compile(r"(un)?lock_listlock\(&[\w>.-]*objects\b")
        recalc = re.compile(r"\bbackdrop_(calc_virtual|pos_slider|scroll)\(|\bbackdrop_show_objects\([^;]*BDSF_RECALC")
        nested = []
        for path in sorted(PROG.glob("*.c")):
            depth = 0
            for number, line in enumerate(path.read_text(encoding="latin-1").splitlines(), 1):
                line = re.sub(r"//.*", "", line)
                if line.startswith("}"):
                    depth = 0
                match = lock.search(line)
                if match:
                    depth = max(0, depth - 1) if match.group(1) else depth + 1
                elif depth and recalc.search(line):
                    nested.append(f"{path.name}:{number}")
        self.assertEqual(nested, [])

        # Called with the list locked, so it must not ask for a refresh
        leftouts = slice_between(read_source("backdrop_leftout.c"), "void backdrop_add_leftouts(", "BackdropObject *backdrop_create_shortcut(")
        self.assertNotIn("BLOF_REFRESH", strip_comments(leftouts))

    def test_lister_init_unlocks_buffer_list_on_failure(self):
        source = read_source("lister_proc.c")
        init_fn = slice_between(source, "IPC_StartupCode(lister_init", "IPC_EntryCode(lister_code)")
        self.assertIn("unlock_listlock(&GUI->buffer_list);\n\t\treturn 0;", init_fn)

    def test_rexx_proc_returns_zero_without_rexx_port_and_cleans_up(self):
        source = read_source("rexx_proc.c")

        entry = slice_between(source, "IPC_EntryCode(rexx_proc)", "BOOL rexx_process_msg(")
        startup_fail = slice_between(entry, "// Do startup", "#if 0")
        self.assertIn("RemPort(rexx_port);", startup_fail)
        self.assertIn("if (GUI->rexx_proc == ipc)\n\t\t\t\tGUI->rexx_proc = 0;", startup_fail)
        self.assertLess(startup_fail.index("GUI->rexx_proc = 0;"), startup_fail.index("IPC_Free(ipc);"))
        self.assertIn("IPC_Free(ipc);", startup_fail)

        cleanup = slice_between(entry, "flush_port(notify_port);", "IPC_Goodbye(ipc")
        self.assertIn("while ((amsg = (struct AppMessage *)GetMsg(GUI->rexx_app_port)))", cleanup)
        self.assertLess(cleanup.index("GetMsg(GUI->rexx_app_port)"), cleanup.index("DeleteMsgPort(GUI->rexx_app_port);"))

        send_msg = slice_between(source, "BOOL rexx_send_msg(", "BOOL rexx_send_rxmsg(")
        self.assertIn("if (!rexx)\n\t{\n\t\tFreeRexxMsgEx(msg);\n\t\treturn 0;\n\t}", send_msg)

    def test_rexx_handler_has_single_permit_on_failure(self):
        source = read_source("rexx_handler.c")
        fn = slice_between(source, "short STDARGS rexx_handler_msg_args(", "CreateRexxMsg")
        self.assertEqual(fn.count("Forbid();"), fn.count("Permit();"))
        err_block = slice_between(source, "if (!(msg = CreateRexxMsg(", "// Go through arguments")
        self.assertNotIn("Permit();", err_block)

    def test_clock_title_error_avoids_recursive_shared_lock_and_guards_window(self):
        source = read_source("clock_task.c")

        title_err = strip_comments(slice_between(source, "void title_error(", "BOOL clock_show_custom_title("))
        self.assertNotIn("IPC_FindProc(", title_err)
        self.assertEqual(title_err.count("GetSemaphore(&GUI->process_list.lock, SEMF_SHARED, 0);"), 1)
        self.assertEqual(title_err.count("FreeSemaphore(&GUI->process_list.lock);"), 1)

        self.assertIn("struct Window *win = IntuitionBase->ActiveWindow;\n\n\t\t\t\t\t\t\t\t\t\tif (win)\n\t\t\t\t\t\t\t\t\t\t\tSetWindowTitles(win,", source)

    def test_check_refresh_msg_forbids_around_full_traversal(self):
        source = read_source("misc.c")
        fn = slice_between(source, "struct IntuiMessage *check_refresh_msg(", "struct Window *WhichWindow(")
        self.assertLess(fn.index("Forbid();"), fn.index("for (msg ="))
        self.assertEqual(fn.count("Forbid();"), 1)
        self.assertEqual(fn.count("Permit();"), 2)

    def test_misc_proc_does_not_close_configopusbase_on_other_module_failure(self):
        source = read_source("misc_proc.c")
        for marker in ("case MENU_ICON_INFO:", "case FUNC_READ:", "case FUNC_SHOW:", "case MODULE_STARTUP:"):
            # Each module block after ConfigOpus must not reference ConfigOpusBase.
            start = source.index(marker)
            end = source.index("\n\t\tbreak;", start)
            self.assertNotIn("ConfigOpusBase", source[start:end], f"Unexpected ConfigOpusBase in {marker}")


if __name__ == "__main__":
    unittest.main()
