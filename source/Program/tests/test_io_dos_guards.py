#!/usr/bin/env python3
"""Regression checks for Program I/O, DOS, copy, script, and 64-bit fixes."""

from pathlib import Path
import unittest


ROOT = Path(__file__).resolve().parents[3]
PROG = ROOT / "source" / "Program"


def read_source(name):
    return (PROG / name).read_text(encoding="latin-1")


def slice_between(source, start, end=None):
    start_at = source.index(start)
    if end is None:
        return source[start_at:]
    end_at = source.index(end, start_at)
    return source[start_at:end_at]


class ProgramIoDosGuardTests(unittest.TestCase):
    def test_progress_file64_heap_copies_for_async_ipc_and_function_free_cleans_up(self):
        source = read_source("function_launch.c")

        prog64 = slice_between(source, "void function_progress_file64(", "void function_progress_info(")
        self.assertIn("AllocVec(sizeof(QUAD), 0)", prog64)
        self.assertIn("LISTER_FILE_PROGRESS_TOTAL64, 0, (APTR)copy, copy, 0", prog64)
        self.assertIn("LISTER_FILE_PROGRESS_UPDATE64, 0, (APTR)copy, copy, 0", prog64)
        self.assertIn("FreeVec(copy);", prog64)

        free_fn = slice_between(source, "void function_free(", "IPC_StartupCode(")
        self.assertIn("CloseBuf(handle->script_file);", free_fn)
        self.assertIn("MatchEnd(handle->anchor);", free_fn)
        self.assertIn("UnLock(CurrentDir(handle->recurse_cd));", free_fn)

    def test_copy_and_overwrite_guards(self):
        support = read_source("function_support.c")
        check_dest = slice_between(support, "int check_file_destination(", "int function_error(")
        self.assertIn("SameLock(src_lock, lock)", check_dest)
        self.assertIn("if (same == LOCK_SAME)", check_dest)

        copy_c = read_source("function_copy.c")
        self.assertIn("#define COPY_MAX_BUFFER (1024 * 1024)", copy_c)
        self.assertIn("buffer_size < COPY_MAX_BUFFER", copy_c)
        self.assertIn("ExamineLock64(dest, (FileInfoBlock64 *)handle->d_info);", copy_c)
        self.assertIn("if ((file = strchr(entry->name, '/')))", copy_c)
        self.assertNotIn("file_size -= read_size - size;", copy_c)
        self.assertIn("close_ok = OriginalClose(out_file);", copy_c)
        self.assertIn("close_ok = Close(out_file);", copy_c)
        self.assertIn("if (!close_ok && ret_code == COPY_OK)", copy_c)
        self.assertIn("LONG err_code;", copy_c)

    def test_parse_and_script_guards(self):
        parse_c = read_source("function_parse.c")
        last_case = slice_between(parse_c, "case FUNC_LAST_PATH:", "case FUNC_ALL_PATHS:")
        self.assertIn("(wb_func && entry && entry->type > ENTRY_DEVICE)", last_case)
        self.assertNotIn("(wb_func && entry->type > ENTRY_DEVICE)", last_case)
        add_fn = slice_between(parse_c, "int function_add_filename(", "void function_build_default(")
        self.assertIn("if (slash && len > 0 && func_string[len - 1] != ':' && func_string[len - 1] != '/')", add_fn)
        self.assertIn("func_pos = strlen(function_buf);", parse_c)

        script_c = read_source("function_script.c")
        write_fn = slice_between(script_c, "int function_write_script(", "void function_close_script(")
        self.assertEqual(write_fn.count("WriteBuf("), 4)
        self.assertEqual(write_fn.count("< 0)"), 4)
        self.assertIn("if (WriteBuf(handle->script_file, script_type_intro[type], -1) < 0)", write_fn)
        close_fn = slice_between(script_c, "void function_close_script(")
        self.assertIn("if (CloseBuf(handle->script_file) < 0)\n\t\t\trun_okay = 0;", close_fn)
        self.assertIn("ptr < handle->work_buffer + 512", close_fn)
        self.assertIn("// Launch failed; clean up temporary files", close_fn)

    def test_getsizes_files_and_title_guards(self):
        getsizes = read_source("function_getsizes.c")
        self.assertIn("if (Info(slock, sinfo) && sinfo->id_BytesPerBlock > 0)", getsizes)
        self.assertIn("if (Info(lock, info) && info->id_BytesPerBlock > 0)", getsizes)
        self.assertIn("if (handle->dest_data_block_size > 0 && fileListEntries > 0)", getsizes)
        self.assertIn("dest_blocks = (UQUAD)-1;", getsizes)
        self.assertIn("if (dest_blocks != (UQUAD)-1)", getsizes)

        files_c = read_source("function_files.c")
        self.assertIn("if (!error)\n\t\t((FileInfoBlock64 *)&panchor->ap_Info)->fib_Size64 = (UQUAD)(ULONG)panchor->ap_Info.fib_Size;", files_c)
        self.assertIn("if (handle->dest_block_size && handle->dest_data_block_size > 0)", files_c)
        self.assertIn("if (fileListEntries > 0)", files_c)
        self.assertIn("if (ptr > handle->anchor_path && ptr[-1] == '/')", files_c)
        self.assertIn("if (len == 0)\n\t\treturn entry;", files_c)

        title_c = read_source("lister_title.c")
        self.assertIn("if (buffer->buf_TotalDiskSpace64 > 0 && !(lister->more_flags & LISTERF_TITLEBARRED) &&", title_c)

        show_c = read_source("lister_show.c")
        self.assertIn("if (!GetDiskInfo(buffer->buf_Path, info))", show_c)

    def test_dos_port_and_error_guards(self):
        cli_c = read_source("function_cli.c")
        self.assertIn("if (fh && fh->fh_Type)\n\t\t\tSetConsoleTask(fh->fh_Type);", cli_c)

        links_c = read_source("links.c")
        self.assertIn("if (fl && fl->fl_Task && ReadLink(fl->fl_Task,", links_c)

        eject_c = read_source("disk_eject.c")
        self.assertIn("!(proc->dvp_Flags & DVPF_ASSIGN) && proc->dvp_Port &&", eject_c)

        readdir_c = read_source("function_readdir.c")
        self.assertIn("if (source_path[0])", readdir_c)
        self.assertIn("if (Info(lock, info))", readdir_c)
        self.assertIn("else if (proc && proc->dvp_Port && buffer->user_info &&", readdir_c)
        self.assertIn("else if (proc && proc->dvp_Port && buffer->group_info &&", readdir_c)

        devlist_c = read_source("function_devicelist.c")
        self.assertIn("if (!(proc = GetDeviceProc((char *)(node + 1), 0)))\n\t\t\t\t\t\tcontinue;", devlist_c)

        misc_c = read_source("misc.c")
        self.assertIn("res = (proc->dvp_Port) ? DoPkt(", misc_c)
        self.assertIn("long res=0;", misc_c)

        path_c = read_source("path_routines.c")
        self.assertIn("if (!proc->dvp_Port || !DoPkt(", path_c)

        delete_c = read_source("function_delete.c")
        self.assertIn("LONG err_code;", delete_c)
        self.assertIn("if ((ret = SetProtection(source_file, 0)))\n\t\t\t\t\t\t\tret = 1;\n\t\t\t\t\t\telse if ((ret = function_error(", delete_c)


if __name__ == "__main__":
    unittest.main()
