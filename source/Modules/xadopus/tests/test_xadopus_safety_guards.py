#!/usr/bin/env python3
"""Security and memory-safety regression checks for xadopus.module."""

import pathlib
import re
import subprocess
import tempfile
import unittest


XADOPUS_DIR = pathlib.Path(__file__).resolve().parent.parent


def read_src(name: str) -> str:
    return (XADOPUS_DIR / name).read_text(encoding="latin-1")


def extract_c_function(source: str, signature_pattern: str) -> str:
    match = re.search(signature_pattern, source, re.MULTILINE)
    if not match:
        raise AssertionError(f"Could not find function matching: {signature_pattern}")
    brace_start = source.index("{", match.start())
    depth = 0
    for idx in range(brace_start, len(source)):
        ch = source[idx]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return source[match.start() : idx + 1]
    raise AssertionError(f"Unbalanced braces for: {signature_pattern}")


class XADopusSafetyGuardsTests(unittest.TestCase):
    def test_buffer_and_path_guards_present(self) -> None:
        src = read_src("XADopus.c")
        hdr = read_src("XADopus.h")
        prog = read_src("XADopus_progress.c")

        self.assertNotIn("UBYTE x, buf[50];", src)
        self.assertNotIn("char buf[50];", src)
        self.assertNotIn('sprintf(tf->FileName, "T:%s",', src)
        self.assertNotIn("strcpy(tree->fib.fib_FileName, name);", src)
        self.assertNotIn("strcpy(tree->fib.fib_Comment, xfi->xfi_Comment);", src)
        self.assertNotIn('strcat(data.rootpath, ":");', src)
        self.assertIn("rootpath[128]", hdr)
        self.assertIn("if (strlen(filename) + 2 > sizeof(data.rootpath))", src)
        self.assertIn("snprintf(data.rootpath, sizeof(data.rootpath), \"%s:\", filename);", src)
        self.assertIn("char *colon = strchr(data->listpath, ':');", src)
        self.assertNotIn("while (*path++ != ':')", src)
        self.assertIn(
            "(*rel ? !XADIsSafeRelativePath(rel) : !XADFileInfoIsDirectory(xfi))",
            src,
        )
        self.assertIn("if (*rel && !AddPart(TreeName, rel, 1024))", src)
        self.assertIn("if (!FileName || !TreeName || !Drawer)", src)
        self.assertIn("if (!xfi)\n\t\treturn (FALSE);", src)
        self.assertIn("if (!xdi)\n\t\treturn (FALSE);", src)
        self.assertIn("XADIsViewCommand(a0)", src)
        self.assertNotIn("strstr(viewcmds, a0)", src)
        self.assertIn("XADIsSafeRelativePath(xfi->xfi_FileName)", src)
        self.assertIn("XADFormatTempName(tf->FileName, sizeof(tf->FileName),", src)
        self.assertIn("FreeMemHandle(data.rhand);", src)

        self.assertNotIn("sprintf(mess,", prog)
        self.assertIn("snprintf(mess, sizeof(mess),", prog)
        self.assertIn("snprintf(data->buf,", prog)

    def test_path_and_temp_helpers_under_asan_ubsan(self) -> None:
        src = read_src("XADopus.c")
        safe_path_fn = extract_c_function(src, r"^static BOOL XADIsSafeRelativePath\(")
        temp_name_fn = extract_c_function(src, r"^static BOOL XADFormatTempName\(")
        sanitize_fn = extract_c_function(src, r"^static void XADCopySanitizedArg\(")
        view_fn = extract_c_function(src, r"^static BOOL XADIsViewCommand\(")

        harness = f"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef int BOOL;
#define TRUE 1
#define FALSE 0
#define stricmp strcasecmp

{safe_path_fn}
{temp_name_fn}
{sanitize_fn}
{view_fn}

int main(void) {{
    /* Valid relative archive paths */
    assert(XADIsSafeRelativePath("file.txt"));
    assert(XADIsSafeRelativePath("dir/sub/file.txt"));
    assert(XADIsSafeRelativePath("dir/sub/"));
    assert(XADIsSafeRelativePath("a.b/c..d"));

    /* Dangerous paths: traversal, AmigaDOS volume/parent, control chars */
    assert(!XADIsSafeRelativePath(NULL));
    assert(!XADIsSafeRelativePath(""));
    assert(!XADIsSafeRelativePath("/abs"));
    assert(!XADIsSafeRelativePath("SYS:C/evil"));
    assert(!XADIsSafeRelativePath("dir/RAM:evil"));
    assert(!XADIsSafeRelativePath("dir//parent"));
    assert(!XADIsSafeRelativePath("../escape"));
    assert(!XADIsSafeRelativePath("dir/../escape"));
    assert(!XADIsSafeRelativePath("dir/.."));
    assert(!XADIsSafeRelativePath("./file"));
    assert(!XADIsSafeRelativePath("dir\\nevil"));

    /* Temp filename bounding & sanitization */
    char tf[110];
    assert(XADFormatTempName(tf, sizeof(tf), "dir/sub/foo.txt"));
    assert(strcmp(tf, "T:foo.txt") == 0);
    assert(XADFormatTempName(tf, sizeof(tf), "SYS:bad\\"name\\r\\n.txt"));
    assert(strcmp(tf, "T:bad_name__.txt") == 0);

    char longname[300];
    memset(longname, 'x', sizeof(longname) - 1);
    longname[sizeof(longname) - 1] = 0;
    assert(XADFormatTempName(tf, sizeof(tf), longname));
    assert(strlen(tf) == sizeof(tf) - 1);
    assert(tf[0] == 'T' && tf[1] == ':');
    assert(!XADFormatTempName(tf, sizeof(tf), "dir/"));
    assert(!XADFormatTempName(tf, sizeof(tf), "."));
    assert(!XADFormatTempName(tf, sizeof(tf), ".."));
    assert(!XADFormatTempName(tf, sizeof(tf), "dir/.."));

    /* Command sanitization & exact view command match */
    char clean[32];
    XADCopySanitizedArg(clean, sizeof(clean), "a\\"b\\r\\nc");
    assert(strcmp(clean, "a b  c") == 0);

    assert(XADIsViewCommand("Read"));
    assert(XADIsViewCommand("hexread"));
    assert(!XADIsViewCommand("ea"));
    assert(!XADIsViewCommand("ReadAll"));

    puts("xadopus safety helper tests passed");
    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as tmpdir:
            src_path = pathlib.Path(tmpdir) / "xadopus_safety_harness.c"
            bin_path = pathlib.Path(tmpdir) / "xadopus_safety_harness"
            src_path.write_text(harness, encoding="utf-8")
            subprocess.run(
                ["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(src_path), "-o", str(bin_path)],
                check=True,
                capture_output=True,
                text=True,
            )
            result = subprocess.run([str(bin_path)], check=True, capture_output=True, text=True)
            self.assertIn("xadopus safety helper tests passed", result.stdout)


if __name__ == "__main__":
    unittest.main()
