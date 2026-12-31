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
        self.assertIn("XADIsSafeRelativePath(XADFileInfoName(xfi))", src)
        self.assertIn("XADFormatTempName(tf->FileName,", src)
        self.assertIn("XADNextTempSeq()", src)
        self.assertIn("XADCreateTempDrawer(tf->FileName)", src)
        self.assertIn("char FileName[160];", hdr)
        self.assertIn("FreeMemHandle(data.rhand);", src)

        self.assertNotIn("sprintf(mess,", prog)
        self.assertIn("snprintf(mess, sizeof(mess),", prog)
        self.assertIn("snprintf(data->buf,", prog)

    def test_path_and_temp_helpers_under_asan_ubsan(self) -> None:
        src = read_src("XADopus.c")
        safe_path_fn = extract_c_function(src, r"^static BOOL XADIsSafeRelativePath\(")
        entry_name_fn = extract_c_function(src, r"^static char \*XADFileInfoName\(")
        skip_entry_fn = extract_c_function(src, r"^static BOOL XADFileInfoSkipListerEntry\(")
        extractable_fn = extract_c_function(src, r"^static BOOL XADFileInfoExtractable\(")
        temp_name_fn = extract_c_function(src, r"^static BOOL XADFormatTempName\(")
        sanitize_fn = extract_c_function(src, r"^static void XADCopySanitizedArg\(")
        view_fn = extract_c_function(src, r"^static BOOL XADIsViewCommand\(")

        harness = f"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef int BOOL;
typedef unsigned long ULONG;
#define TRUE 1
#define FALSE 0
#define stricmp strcasecmp

#define XADFIF_INFOTEXT (1 << 5)
#define XADFIF_NOFILENAME (1 << 10)
struct xadFileInfo {{
    char *xfi_FileName;
    ULONG xfi_Flags;
}};

{safe_path_fn}
{entry_name_fn}
{skip_entry_fn}
{extractable_fn}
{temp_name_fn}
{sanitize_fn}
{view_fn}

/* The name an entry is extracted to, or NULL if it is left out */
static const char *extracted(char *name, ULONG flags) {{
    struct xadFileInfo xfi = {{ name, flags }};

    return XADFileInfoExtractable(&xfi) ? XADFileInfoName(&xfi) : NULL;
}}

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

    /* "tar -c ." stores every name with a leading "./" */
    assert(strcmp(extracted("./file", 0), "file") == 0);
    assert(strcmp(extracted("./dir/", 0), "dir/") == 0);
    assert(strcmp(extracted("././dir/file", 0), "dir/file") == 0);
    assert(strcmp(extracted("dir/file", 0), "dir/file") == 0);
    assert(strcmp(extracted(".profile", 0), ".profile") == 0);
    assert(!extracted("./", 0));
    assert(!extracted(".", 0));
    assert(!extracted("./../escape", 0));
    assert(!extracted(".//abs", 0));
    assert(!extracted("./SYS:C/evil", 0));
    assert(!extracted("dir/./file", 0));
    assert(!extracted(NULL, 0));
    assert(!extracted("./file", XADFIF_INFOTEXT));
    assert(!extracted("./file", XADFIF_NOFILENAME));

    /* Temp filename bounding, uniqueness, basename preservation & sanitization */
    char tf[160];
    char tf2[160];
    assert(XADFormatTempName(tf, sizeof(tf), "dir/sub/foo.txt", 0x1234UL, 1UL));
    assert(strcmp(tf, "T:x1234_1/foo.txt") == 0);
    assert(XADFormatTempName(tf, sizeof(tf), "SYS:bad\\"name\\r\\n.txt", 0x1234UL, 2UL));
    assert(strcmp(tf, "T:x1234_2/bad_name__.txt") == 0);

    /* Preserves exact basename for filetype rules (e.g. numeric bitmap fonts) */
    assert(XADFormatTempName(tf, sizeof(tf), "Fonts/8", 0x1234UL, 0x11UL));
    assert(strcmp(tf, "T:x1234_11/8") == 0);
    assert(strcmp(strrchr(tf, '/') + 1, "8") == 0);

    /* Entries whose sanitized basenames collide must get distinct temp paths */
    assert(XADFormatTempName(tf, sizeof(tf), "report'1.txt", 0x1234UL, 3UL));
    assert(XADFormatTempName(tf2, sizeof(tf2), "report_1.txt", 0x1234UL, 4UL));
    assert(strcmp(tf, tf2) != 0);
    assert(strcmp(tf, "T:x1234_3/report_1.txt") == 0);
    assert(strcmp(tf2, "T:x1234_4/report_1.txt") == 0);

    /* Long filename preserves trailing extension and respects buffer bound */
    char longname[300];
    memset(longname, 'x', sizeof(longname) - 5);
    memcpy(longname + sizeof(longname) - 5, ".txt", 5);
    assert(XADFormatTempName(tf, sizeof(tf), longname, 0x1234UL, 5UL));
    assert(strlen(tf) == sizeof(tf) - 1);
    assert(strcmp(tf + strlen(tf) - 4, ".txt") == 0);
    assert(tf[0] == 'T' && tf[1] == ':');
    assert(!XADFormatTempName(tf, sizeof(tf), "dir/", 0x1234UL, 6UL));
    assert(!XADFormatTempName(tf, sizeof(tf), ".", 0x1234UL, 7UL));
    assert(!XADFormatTempName(tf, sizeof(tf), "..", 0x1234UL, 8UL));
    assert(!XADFormatTempName(tf, sizeof(tf), "dir/..", 0x1234UL, 9UL));
    assert(!XADFormatTempName(tf, 10, "a.txt", 0x1234UL, 10UL));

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
