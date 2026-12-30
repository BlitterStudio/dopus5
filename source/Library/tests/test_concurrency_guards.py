#!/usr/bin/env python3
"""Regression checks for Library concurrency, IPC, notification, and patch fixes."""

import re
from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[3]
LIB = ROOT / "source" / "Library"


def read_source(name):
    return (LIB / name).read_text(encoding="latin-1")


def strip_comments(source):
    source = re.sub(r"/\*.*?\*/", "", source, flags=re.S)
    return re.sub(r"//[^\n]*", "", source)


def slice_between(source, start, end=None):
    start_at = source.index(start)
    if end is None:
        return source[start_at:]
    end_at = source.index(end, start_at)
    return source[start_at:end_at]


class LibraryConcurrencyGuardTests(unittest.TestCase):
    def test_ipc_checks_create_msgport_results(self):
        source = read_source("ipc.c")

        launch = strip_comments(slice_between(source, "int LIBFUNC L_IPC_Launch", "int LIBFUNC L_IPC_Startup"))
        self.assertLess(launch.index("CreateMsgPort()"), launch.index("CreateNewProc(tags)"))
        self.assertIn("L_IPC_Startup(ipc, (APTR)data, reply);", launch)
        self.assertIn("DeleteMsgPort(reply);", launch)

        startup = slice_between(source, "int LIBFUNC L_IPC_Startup", "STATIC ULONG CallStartupCode")
        self.assertIn("if (!reply && !(port = reply = CreateMsgPort()))\n\t\treturn 0;", startup)

        cmd = slice_between(source, "IPTR LIBFUNC L_IPC_Command", "IPTR LIBFUNC L_IPC_SafeCommand")
        self.assertIn("if (!(port = CreateMsgPort()))\n\t\t{\n\t\t\tL_FreeMemH(msg);\n\t\t\treturn 0;\n\t\t}", cmd)

    def test_notify_handles_sync_removal_signal_alloc_and_set_lock(self):
        source = read_source("notify.c")

        remove_fn = slice_between(source, "void LIBFUNC L_RemoveNotifyRequest", "void LIBFUNC L_SendNotifyMsg")
        self.assertIn("msg->dn_Msg.mn_Node.ln_Name == (char *)notify_msg_tag", remove_fn)
        self.assertIn("msg->dn_UserData == node->userdata", remove_fn)
        self.assertIn("if (msg->dn_Msg.mn_ReplyPort)\n\t\t\t\tReplyMsg((struct Message *)msg);", remove_fn)

        send_fn = slice_between(source, "void LIBFUNC L_SendNotifyMsg", "void LIBFUNC L_SetNotifyRequest")
        self.assertIn("msg->dn_Msg.mn_Node.ln_Name = (char *)notify_msg_tag;", send_fn)
        self.assertNotIn("SIGB_INTUITION", strip_comments(send_fn))
        self.assertIn("AllocSignal(-1)", send_fn)
        self.assertIn("reply_port.mp_Node.ln_Type = NT_MSGPORT;", send_fn)
        self.assertIn("reply_port.mp_Node.ln_Name = NULL;", send_fn)
        self.assertIn("if (sigbit != -1)\n\t\tFreeSignal(sigbit);", send_fn)

        set_fn = slice_between(source, "void LIBFUNC L_SetNotifyRequest")
        self.assertIn("notify_lock, SEMF_EXCLUSIVE, 0", set_fn)
        self.assertIn("L_FreeSemaphore(&((struct LibData *)libbase->ml_UserData)->notify_lock);", set_fn)

    def test_launcher_dos_registers_wait_before_systemtags_and_guards_timer(self):
        source = read_source("launcher.c")

        dos_branch = slice_between(source, "// DOS launch?", "// Workbench launch")
        cmd_ok_pos = dos_branch.index("msg->command = 1;")
        reg_pos = dos_branch.index("packet->exit_reply = msg;")
        in_clear_pos = dos_branch.index("packet->in = 0;")
        count_pos = dos_branch.index("++data->launch_count;")
        syscmd_pos = dos_branch.index("if (SystemTags(")

        self.assertLess(cmd_ok_pos, reg_pos)
        self.assertLess(reg_pos, syscmd_pos)
        self.assertLess(in_clear_pos, syscmd_pos)
        self.assertLess(count_pos, syscmd_pos)
        self.assertIn("if (packet->wait)\n\t\t\t\t\t\t\tmsg = 0;", dos_branch)
        self.assertIn("packet->in = launch_in;", dos_branch)
        self.assertIn("packet->out = launch_out;", dos_branch)
        self.assertIn("if (--data->launch_count == 0)\n\t\t\t\t\t\t\t\t--DOpusBase->libBase.lib_OpenCnt;", dos_branch)

        self.assertIn("if (packet->wait == LAUNCH_WAIT_TIMEOUT && timer)", source)
        self.assertIn("if (timer)\n\t\t\t\t\tStartTimer(timer, DOSLIST_TIMER, 0);", source)

    def test_dos_patch_protects_last_file_and_frees_delete_buf_on_failure(self):
        source = read_source("dos_patch.c")

        del_fn = slice_between(source, "L_PatchedDeleteFile", "L_OriginalDeleteFile")
        self.assertIn("if (!res)\n\t\t{\n\t\t\tFreeVec(buf);", del_fn)

        close_fn = slice_between(source, "L_PatchedClose", "L_OriginalClose")
        self.assertIn(
            "ObtainSemaphore(&data->file_list.lock);\n\t\tif (data->last_file == file)\n\t\t\tdata->last_file = 0;\n\t\tReleaseSemaphore(&data->file_list.lock);",
            close_fn,
        )

        write_fn = strip_comments(slice_between(source, "PATCHED_3(LONG, LIBFUNC L_PatchedWrite", "L_OriginalWrite"))
        self.assertIn("ObtainSemaphore(&data->file_list.lock);", write_fn)
        self.assertIn("data->last_file = file;", write_fn)
        self.assertLess(write_fn.index("data->last_file = file;"), write_fn.index("ReleaseSemaphore(&data->file_list.lock);"))
        self.assertNotIn("find_filehandle(", write_fn)

    def test_applist_lock_count_updates_atomically_under_forbid(self):
        source = read_source("wb.c")

        lock_fn = slice_between(source, "APTR LIBFUNC L_LockAppList", "APTR LIBFUNC L_NextAppEntry")
        self.assertIn("Forbid();\n\t++wb_data->lock_count;\n\tPermit();", lock_fn)

        unlock_fn = slice_between(source, "void LIBFUNC L_UnlockAppList", "//// CloseWorkbench patch")
        self.assertIn("Forbid();\n\t\tif (wb_data->lock_count > 0)\n\t\t{\n\t\t\t--wb_data->lock_count;\n\t\t\tunlock = TRUE;\n\t\t}\n\t\tPermit();", unlock_fn)
        self.assertLess(unlock_fn.index("--wb_data->lock_count;"), unlock_fn.index("L_FreeSemaphore(&wb_data->patch_lock);"))


if __name__ == "__main__":
    unittest.main()
