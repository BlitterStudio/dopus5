import pathlib
import subprocess
import tempfile
import unittest

REPO_ROOT = pathlib.Path(__file__).resolve().parents[4]
THEMES_C = REPO_ROOT / "source" / "Modules" / "themes" / "themes.c"
ICON_C = REPO_ROOT / "source" / "Modules" / "icon" / "icon.c"
FIXICONS_C = REPO_ROOT / "source" / "Modules" / "fixicons" / "fixicons.c"
DISKINFO_C = REPO_ROOT / "source" / "Modules" / "diskinfo" / "diskinfo.c"
FORMAT_C = REPO_ROOT / "source" / "Modules" / "format" / "format.c"


def extract_c_function(source: str, signature_prefix: str) -> str:
    start = source.index(signature_prefix)
    brace = source.index("{", start)
    depth = 0
    for idx in range(brace, len(source)):
        if source[idx] == "{":
            depth += 1
        elif source[idx] == "}":
            depth -= 1
            if depth == 0:
                return source[start : idx + 1]
    raise AssertionError(f"Unclosed function for {signature_prefix}")


class UtilityModulesSafetyTests(unittest.TestCase):
    def test_themes_helpers_asan_ubsan(self):
        src = THEMES_C.read_text(encoding="utf-8", errors="replace")
        helpers = "\n\n".join(
            [
                extract_c_function(src, "static void themes_copy_str("),
                extract_c_function(src, "static void themes_append_str("),
                extract_c_function(src, "static void themes_append_sanitized("),
                extract_c_function(src, "static void themes_append_theme_suffix("),
            ]
        )
        harness = f"""
#include <assert.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>
#define stricmp strcasecmp

{helpers}

int main(void) {{
    char buf[16];

    themes_copy_str(buf, sizeof(buf), "0123456789ABCDEFGH");
    assert(strcmp(buf, "0123456789ABCDE") == 0);

    themes_copy_str(buf, sizeof(buf), "a");
    themes_append_sanitized(buf, sizeof(buf), "'\\"\\r\\nx");
    assert(strcmp(buf, "a    x") == 0);

    themes_copy_str(buf, sizeof(buf), "0123456789ABC");
    themes_append_theme_suffix(buf, sizeof(buf));
    assert(strcmp(buf, "0123456789ABC") == 0);

    themes_copy_str(buf, sizeof(buf), "my");
    themes_append_theme_suffix(buf, sizeof(buf));
    assert(strcmp(buf, "my.theme") == 0);

    themes_append_theme_suffix(buf, sizeof(buf));
    assert(strcmp(buf, "my.theme") == 0);

    themes_copy_str(buf, sizeof(buf), NULL);
    assert(buf[0] == '\\0');

    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as tmpdir:
            c_path = pathlib.Path(tmpdir) / "test_themes_helpers.c"
            bin_path = pathlib.Path(tmpdir) / "test_themes_helpers"
            c_path.write_text(harness, encoding="utf-8")
            subprocess.run(
                [
                    "cc",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-fsanitize=address,undefined",
                    str(c_path),
                    "-o",
                    str(bin_path),
                ],
                check=True,
            )
            subprocess.run([str(bin_path)], check=True)

    def test_icon_guards_present(self):
        src = ICON_C.read_text(encoding="utf-8", errors="replace")
        self.assertIn("icon_copy_str(data->title, sizeof(data->title), tmp);", src)
        self.assertIn("cmd_size = strlen(data->edit_command) + strlen(data->tempname) + 2;", src)
        self.assertIn("if (window->UserPort && process == window->UserPort->mp_SigTask)", src)
        self.assertIn("if (a > 0 && data->name[a - 1] == ':')", src)
        self.assertIn("if (data->icon)\n\t\t\tdata->icon->do_Type = WBDISK;", src)

    def test_fixicons_print_result_bounded(self):
        src = FIXICONS_C.read_text(encoding="utf-8", errors="replace")
        fn = extract_c_function(src, "void print_result(")
        self.assertNotIn("strcpy(", fn)
        self.assertNotIn("strcat(", fn)
        self.assertNotIn("lsprintf(", fn)
        self.assertIn("fixicons_copy_str(buf, sizeof(buf),", fn)
        self.assertIn("fixicons_append_str(buf, sizeof(buf), path);", fn)

    def test_themes_arexx_sanitized_and_error_cleanup(self):
        src = THEMES_C.read_text(encoding="utf-8", errors="replace")
        convert_fn = extract_c_function(src, "short convert_theme(")
        self.assertIn("if (in)\n\t\t\tCloseBuf(in);", convert_fn)
        self.assertIn("if (sounds)\n\t\t\tAtt_RemList(sounds, REMLIST_FREEDATA);", convert_fn)
        self.assertIn("themes_copy_str(wallpaper, sizeof(wallpaper), buf);", convert_fn)
        self.assertIn("themes_write_sanitized(file, wallpaper);", convert_fn)
        self.assertIn("themes_write_sanitized(file, (char *)node->data);", convert_fn)
        self.assertNotIn("strcpy(wallpaper, buf);", convert_fn)
        self.assertIn("void convert_theme_file(char *file, size_t file_size)", src)

    def test_diskinfo_and_format_bounded(self):
        diskinfo_src = DISKINFO_C.read_text(encoding="utf-8", errors="replace")
        format_src = FORMAT_C.read_text(encoding="utf-8", errors="replace")
        self.assertIn("while (i + 1 < sizeof(data->title) && data->buffer[i])", diskinfo_src)
        self.assertNotIn('lsprintf(trash_name, "%sTrashcan"', format_src)
        self.assertIn("if (slen + 8 < sizeof(trash_name))", format_src)


if __name__ == "__main__":
    unittest.main()
