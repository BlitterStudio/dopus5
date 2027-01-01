#!/usr/bin/env python3
"""Regression checks for Library I/O, DOS, and 64-bit safety fixes."""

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


class LibraryIoDosGuardTests(unittest.TestCase):
    def test_64bit_examine_and_match_avoid_sign_extension_and_check_success(self):
        source = read_source("64bit.c")

        for start, end, check in (
            ("BOOL LIBFUNC L_ExamineLock64", "BOOL LIBFUNC L_ExamineNext64", "if (success)\n\t\tfib->fib_Size64 = (UQUAD)(ULONG)((struct FileInfoBlock *)fib)->fib_Size;"),
            ("BOOL LIBFUNC L_ExamineNext64", "BOOL LIBFUNC L_ExamineHandle64", "if (success)\n\t\tfib->fib_Size64 = (UQUAD)(ULONG)((struct FileInfoBlock *)fib)->fib_Size;"),
            ("BOOL LIBFUNC L_ExamineHandle64", "LONG LIBFUNC L_MatchFirst64", "if (success)\n\t\tfib->fib_Size64 = (UQUAD)(ULONG)((struct FileInfoBlock *)fib)->fib_Size;"),
            ("LONG LIBFUNC L_MatchFirst64", "LONG LIBFUNC L_MatchNext64", "if (!error)\n\t\t((FileInfoBlock64 *)&panchor->ap_Info)->fib_Size64 = (UQUAD)(ULONG)panchor->ap_Info.fib_Size;"),
            ("LONG LIBFUNC L_MatchNext64", "// Unfinished", "if (!error)\n\t\t((FileInfoBlock64 *)&panchor->ap_Info)->fib_Size64 = (UQUAD)(ULONG)panchor->ap_Info.fib_Size;"),
        ):
            fn = slice_between(source, start, end)
            self.assertIn(check, fn)
            self.assertNotIn("(UQUAD)((struct FileInfoBlock *)fib)->fib_Size", fn)
            self.assertNotIn("(UQUAD)panchor->ap_Info.fib_Size", fn)

        self.assertGreaterEqual(source.count("panchor->ap_Current"), 2)
        self.assertGreaterEqual(source.count("NameFromLock("), 3)
        self.assertGreaterEqual(source.count("if (NameFromLock("), 3)

    def test_buffered_io_bounds_line_and_propagates_flush_errors(self):
        source = read_source("buffered_io.c")

        read_buf = slice_between(source, "long LIBFUNC L_ReadBuf(", "long LIBFUNC L_WriteBuf(")
        self.assertIn("if (L_FlushBuf(file) < 0)\n\t\t\treturn -1;", read_buf)

        write_buf = slice_between(source, "long LIBFUNC L_WriteBuf(", "long LIBFUNC L_FlushBuf(")
        self.assertIn("if (error < 0)\n\t\t\treturn error;", write_buf)
        self.assertLess(write_buf.index("if (error < 0)\n\t\t\treturn error;"), write_buf.index("memcpy(((BufFile *)file)->buffer, data + write_size"))

        flush_buf = slice_between(source, "long LIBFUNC L_FlushBuf(", "long LIBFUNC L_SeekBuf(")
        self.assertIn("if (total >= 0 && total < pending)\n\t\t\ttotal = -1;", flush_buf)

        seek_buf = slice_between(source, "long LIBFUNC L_SeekBuf(", "long LIBFUNC L_ExamineBuf(")
        self.assertIn("if (L_FlushBuf(file) < 0)\n\t\t\treturn -1;", seek_buf)

        read_line = slice_between(source, "long LIBFUNC L_ReadBufLine(")
        self.assertIn("while (1)", read_line)
        self.assertIn("if (read_size < size - 1)", read_line)
        self.assertNotIn("while (read_size < size)", read_line)
        self.assertNotIn("while (read_size < size - 1)", read_line)

    def test_diskio_and_devices_validate_fssm_and_bounds(self):
        diskio = read_source("diskio.c")
        self.assertLess(
            diskio.index("if (!dl->dol_Task || !L_GetDeviceUnit(dl->dol_misc.dol_handler.dol_Startup, handle->dh_device, 0))"),
            diskio.index("handle->dh_startup->fssm_Environ"),
        )
        self.assertNotIn("if (!handle->dh_result)", diskio)

        devices = read_source("devices.c")
        get_unit = slice_between(devices, "BOOL LIBFUNC L_GetDeviceUnit(")
        # A handler's option string must be rejected before its bytes are used as a pointer (issue #379)
        first_device_use = get_unit.index("fssm->fssm_Device")
        self.assertLess(get_unit.index("if (fssm->fssm_Unit > 0xffffff)"), first_device_use)
        self.assertLess(get_unit.index("TypeOfMem(de) == 0 || de->de_TableSize > 0xff"), first_device_use)
        self.assertIn("AROS_BSTR_ADDR(fssm->fssm_Device)", get_unit)
        self.assertIn("AROS_BSTR_strlen(fssm->fssm_Device)", get_unit)
        self.assertIn("if (len > 31)", get_unit)
        self.assertIn("CopyMem(devptr, device, len);", get_unit)
        self.assertIn("device[len] = 0;", get_unit)
        self.assertNotIn("strcpy(device, devptr);", get_unit)

    def test_dos_patch_fixes_delete_leak_relabel_fib_and_write_error(self):
        source = read_source("dos_patch.c")

        del_fn = slice_between(source, "L_PatchedDeleteFile", "L_OriginalDeleteFile")
        self.assertIn("if (!res)\n\t\t{\n\t\t\tFreeVec(buf);", del_fn)

        relabel_fn = slice_between(source, "L_PatchedRelabel", "L_OriginalRelabel")
        self.assertIn("D_S(struct FileInfoBlock, fib)", relabel_fn)
        self.assertIn("stccpy(fib->fib_FileName, name, sizeof(fib->fib_FileName));", relabel_fn)
        self.assertNotIn("strcpy(fib.fib_FileName, name);", relabel_fn)

        write_fn = slice_between(source, "L_PatchedWrite", "L_OriginalWrite")
        self.assertIn("return -1;", write_fn)

    def test_launcher_guards_ipc_and_frees_failed_async_packets(self):
        source = read_source("launcher.c")

        self.assertLess(
            source.index("void free_launch_packet(struct LibData *data, LaunchPacket *packet);"),
            source.index("BOOL LIBFUNC L_WB_LaunchNotify("),
        )
        for start, end in (
            ("BOOL LIBFUNC L_WB_LaunchNotify(", "BOOL LIBFUNC L_CLI_Launch("),
            ("BOOL LIBFUNC L_CLI_Launch(", "void LIBFUNC L_MUFSLogin("),
        ):
            fn = slice_between(source, start, end)
            self.assertIn("if (!launcher_ipc || !launcher_ipc->command_port || (launcher_ipc->flags & IPCF_INVALID))", fn)
            self.assertIn("if (!result && !wait)\n\t\tfree_launch_packet(0, packet);", fn)


if __name__ == "__main__":
    unittest.main()
