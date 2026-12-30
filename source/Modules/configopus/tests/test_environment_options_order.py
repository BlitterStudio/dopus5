#!/usr/bin/env python3
"""Regression checks for Environment settings tab grouping and order."""

from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[4]
CONFIG_C = ROOT / "source" / "Modules" / "configopus" / "config.c"
ENVIRONMENT_DATA_C = ROOT / "source" / "Modules" / "configopus" / "config_environment_data.c"
STRING_DATA_H = ROOT / "source" / "Modules" / "configopus" / "string_data.h"
POLISH_CT = ROOT / "catalogs" / "polski" / "configopus.ct"

EXPECTED_ORDER = [
    # Display and screen
    "ENVIRONMENT_DISPLAY",
    "ENVIRONMENT_PALETTE",
    "ENVIRONMENT_PICTURES",
    "ENVIRONMENT_DISPLAY_OPTIONS",
    # Lister
    "ENVIRONMENT_LISTER_DISPLAY",
    "ENVIRONMENT_LISTER_OPTIONS",
    "ENVIRONMENT_LISTER_SIZE",
    "ENVIRONMENT_LISTER_COLOURS",
    # Desktop and icons
    "ENVIRONMENT_DESKTOP",
    "ENVIRONMENT_ICONS",
    "ENVIRONMENT_ICON_LAYOUT",
    "ENVIRONMENT_ICON_COLOURS",
    # File operations
    "ENVIRONMENT_COPY",
    "ENVIRONMENT_DELETE",
    "ENVIRONMENT_CACHING",
    "ENVIRONMENT_DATE",
    # System and behaviour
    "ENVIRONMENT_OUTPUT_WINDOW",
    "ENVIRONMENT_PATHLIST",
    "ENVIRONMENT_SOUNDLIST",
    "ENVIRONMENT_HIDE",
    "ENVIRONMENT_PRI",
    "ENVIRONMENT_MISC",
]


def parse_environment_options():
    source = ENVIRONMENT_DATA_C.read_text(encoding="latin-1")
    match = re.search(
        r"const\s+SubOptionHandle\s+_environment_options\[\]\s*=\s*\{(?P<body>.*?)\};",
        source,
        re.S,
    )
    if not match:
        raise AssertionError("Could not find _environment_options[]")

    body = match.group("body")
    entries = re.findall(r"\{\s*(ENVIRONMENT_\w+)\s*,\s*(MSG_\w+)\s*,\s*(\w+)\s*\}", body)
    has_sentinel = bool(re.search(r"\{\s*-1\s*\}\s*$", body.strip()))
    return entries, has_sentinel


class EnvironmentOptionsOrderTests(unittest.TestCase):
    def test_build_sub_options_preserves_table_order_without_sorting(self):
        source = CONFIG_C.read_text(encoding="latin-1")
        match = re.search(
            r"Att_List\s*\*build_sub_options\(const\s+SubOptionHandle\s+\*list\)\s*\{(?P<body>.*?)\n\}",
            source,
            re.S,
        )
        if not match:
            raise AssertionError("Could not find build_sub_options()")

        body = match.group("body")
        self.assertNotIn("ADDNODE_SORT", body)
        self.assertRegex(
            body,
            r"Att_NewNode\(\s*options\s*,\s*GetString\(\s*locale\s*,\s*list\[a\]\.name\s*\)\s*,\s*a\s*,\s*0\s*\)\s*;",
        )

    def test_environment_options_are_logically_grouped_and_terminated(self):
        entries, has_sentinel = parse_environment_options()
        option_ids = [item[0] for item in entries]

        self.assertTrue(has_sentinel, "_environment_options[] must end with {-1}")
        self.assertEqual(len(option_ids), len(set(option_ids)), "Duplicate ENVIRONMENT_* entries found")
        self.assertEqual(option_ids, EXPECTED_ORDER)

    def test_environment_option_labels_exist_in_english_and_polish(self):
        entries, _ = parse_environment_options()
        en_source = STRING_DATA_H.read_text(encoding="latin-1")
        pl_source = POLISH_CT.read_text(encoding="iso-8859-2")

        for env_id, msg_id, _ in entries:
            with self.subTest(option=env_id, label=msg_id):
                self.assertRegex(en_source, rf"#define\s+{re.escape(msg_id)}_STR\s+\"")
                self.assertRegex(pl_source, rf"(?m)^{re.escape(msg_id)}\s*$")


if __name__ == "__main__":
    unittest.main()
