import pathlib
import re
import subprocess
import tempfile
import unittest


FTP_DIR = pathlib.Path(__file__).resolve().parent.parent


def read_src(name: str) -> str:
    return (FTP_DIR / name).read_text(encoding="utf-8")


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


class FtpSafetyGuardsTests(unittest.TestCase):
    def test_getreply_and_logprintf_are_hardened(self) -> None:
        ftp_c = read_src("ftp.c")
        lister_c = read_src("ftp_lister.c")

        self.assertIn('logprintf("%s", msg);', ftp_c)
        self.assertIn('logprintf("%s", iobuf);', ftp_c)
        self.assertNotIn("logprintf(iobuf + 4);", ftp_c)
        self.assertNotIn("logprintf(iobuf);", ftp_c)
        self.assertIn("char *msg = (actual >= 4) ? iobuf + 4 : iobuf + actual;", ftp_c)
        self.assertIn("strtoul(isdigit((unsigned char)*p) ? p : p + 1, NULL, 10)", ftp_c)

        self.assertIn("vsnprintf(buf, bufsize, fmt, ap);", lister_c)
        self.assertNotIn("vsprintf(buf, fmt, ap);", lister_c)
        self.assertNotIn("static D_S(struct FileInfoBlock, fib)", lister_c)
        self.assertIn("snprintf(info, sizeof(info),", lister_c)

    def test_parsers_check_null_and_bounds(self) -> None:
        util_c = read_src("ftp_util.c")
        connect_c = read_src("ftp_lister_connect.c")

        self.assertIn('if (!(p = stptok(p, own_grp_byt, OGBLEN, " ")))', util_c)
        self.assertIn('if (!(p = stptok(p, grp_byt_mon, GBMLEN, " ")))', util_c)
        self.assertIn('if (!(p = stptok(p, byt_dat, BDLEN, " ")))', util_c)
        self.assertIn("filedate.min = (p[1] == ':') ? atoi(p + 2) : (p[2] ? atoi(p + 3) : 0);", util_c)
        self.assertIn("while (p2 > p && (*(p2 - 1) == '\\n' || *(p2 - 1) == '\\r'))", util_c)
        self.assertIn("if (strlen(p) < 8 ||", util_c)
        self.assertIn("if (strlen(p) < 7 ||", util_c)
        self.assertIn("if (end_ptr < ptr)", util_c)
        self.assertIn("tolower((unsigned char)line[9])", util_c)

        self.assertIn("strlen(node->fn_ftp.fi_serverr) > 4 &&", connect_c)
        self.assertIn("snprintf(info, sizeof(info),", connect_c)

    def test_arexx_and_leaveout_and_addressbook_guards(self) -> None:
        arexx_c = read_src("ftp_arexx.c")
        main_c = read_src("ftp_main.c")
        addrsupp_c = read_src("ftp_addrsupp.c")

        self.assertNotIn("vsprintf(buf, fmt, ap);", arexx_c)
        self.assertIn("vsnprintf(buf, bufsize, fmt, ap);", arexx_c)
        self.assertIn("rexx_dup_quoted_arg(name)", arexx_c)
        self.assertIn("rexx_dup_sanitized_line(label)", arexx_c)
        self.assertIn("if (!info)\n\t\treturn;", arexx_c)
        self.assertIn('" info3 %s"', arexx_c)

        self.assertIn("if (argc < 6 || !argv[2] || !argv[5])", main_c)
        self.assertIn("if (argc >= 7 && argv[6] && strstr(argv[6], \"subdrop\"))", main_c)
        self.assertIn("append_remote_path_part(", main_c)
        self.assertIn("opus_leaveout(og, node, argv[2]);\n\t\t\t\t\tFreeVec(xm);", main_c)

        self.assertIn("if (len >= bufsize - *pos)", addrsupp_c)
        self.assertIn("#define IMPORT_LINEBUFLEN 1024", addrsupp_c)
        self.assertIn("FGets(cf, buf, IMPORT_LINEBUFLEN)", addrsupp_c)
        self.assertIn("char file[256];", addrsupp_c)
        self.assertIn("e->se_pass[sizeof(e->se_pass) - 1] = 0;", addrsupp_c)
        self.assertIn("conf->oc_anonpass[sizeof(conf->oc_anonpass) - 1] = 0;", addrsupp_c)
        self.assertNotRegex(addrsupp_c, r"IFFReadChunkBytes\(iff,[^\n]+\)\)\)\n\s*;")

    def test_extracted_helpers_under_asan_ubsan(self) -> None:
        util_c = read_src("ftp_util.c")
        addrsupp_c = read_src("ftp_addrsupp.c")
        arexx_c = read_src("ftp_arexx.c")

        add_sat_fn = extract_c_function(util_c, r"^static size_t ftpmod_add_sat\(")
        rawfmt_fn = extract_c_function(util_c, r"^static size_t ftpmod_rawfmt_bound\(")
        append_fn = extract_c_function(addrsupp_c, r"^static BOOL write_entry_append\(")
        append_arg_fn = extract_c_function(addrsupp_c, r"^static BOOL write_entry_append_arg\(")
        dup_quoted_fn = extract_c_function(arexx_c, r"^static char \*rexx_dup_quoted_arg\(")
        dup_san_fn = extract_c_function(arexx_c, r"^static char \*rexx_dup_sanitized_line\(")

        harness = f"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int BOOL;
typedef uintptr_t IPTR;
#define TRUE 1
#define FALSE 0
#define MEMF_ANY 0
#define FTPMOD_MAX_FMT_WIDTH (1UL << 20)

static void *AllocVec(size_t size, unsigned long flags) {{
    (void)flags;
    return malloc(size);
}}
static void FreeVec(void *ptr) {{ free(ptr); }}

{add_sat_fn}
{rawfmt_fn}
{append_fn}
{append_arg_fn}
{dup_quoted_fn}
{dup_san_fn}

int main(void) {{
    char big[1500];
    memset(big, 'A', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;

    /* Positional specifier must pick args[1] (string), NOT args[0] (integer). */
    IPTR pos_args[2] = {{ 42, (IPTR)big }};
    size_t bound = ftpmod_rawfmt_bound("%2$s %1$ld", pos_args, 2);
    assert(bound >= strlen(big) + 32);

    /* Out-of-range positional specifier must not dereference. */
    assert(ftpmod_rawfmt_bound("%9$s", pos_args, 2) >= 1);

    /* Huge width must saturate instead of overflowing size_t. */
    size_t wbound = ftpmod_rawfmt_bound("%99999999999999999999s", pos_args, 0);
    assert(wbound == FTPMOD_MAX_FMT_WIDTH + 1);

    /* write_entry_append_arg must escape ReadArgs metacharacters and reject overflow. */
    char out[64];
    size_t pos = 0;
    out[0] = 0;
    assert(write_entry_append_arg(out, sizeof(out), &pos, "a b\\"c*d\\ne"));
    assert(strcmp(out, "\\"a b*\\"c**d e\\"") == 0);
    assert(!write_entry_append(out, sizeof(out), &pos, big));

    /* ARexx quoting and sanitization. */
    char *q1 = rexx_dup_quoted_arg("hello\\"world");
    assert(strcmp(q1, "'hello\\"world'") == 0);
    FreeVec(q1);

    char *q2 = rexx_dup_quoted_arg("a\\"b'c\\r\\nd");
    assert(strcmp(q2, "\\"a b'c  d\\"") == 0);
    FreeVec(q2);

    char *s1 = rexx_dup_sanitized_line("dir\\r\\ninjected");
    assert(strcmp(s1, "dir  injected") == 0);
    FreeVec(s1);

    puts("ftp safety helper tests passed");
    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as tmpdir:
            src_path = pathlib.Path(tmpdir) / "ftp_safety_harness.c"
            bin_path = pathlib.Path(tmpdir) / "ftp_safety_harness"
            src_path.write_text(harness, encoding="utf-8")
            subprocess.run(
                ["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(src_path), "-o", str(bin_path)],
                check=True,
                capture_output=True,
                text=True,
            )
            result = subprocess.run([str(bin_path)], check=True, capture_output=True, text=True)
            self.assertIn("ftp safety helper tests passed", result.stdout)


if __name__ == "__main__":
    unittest.main()
