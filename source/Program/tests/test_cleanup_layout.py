#!/usr/bin/env python3
"""Runs the sorting and the desktop layout of Clean Up on the host."""

from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest


ARRANGE_C = Path(__file__).resolve().parents[1] / "backdrop_arrange.c"

HARNESS = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef int BOOL;
#define BDOF_NO_POSITION 1

struct Node { struct Node *ln_Succ, *ln_Pred; };
struct List { struct Node *lh_Head, *lh_Tail, *lh_TailPred; };
struct IBox { short Left, Top, Width, Height; };
typedef struct
{
	struct Node node;
	unsigned long flags;
	struct IBox pos;
	unsigned long value;
	char name;
} BackdropObject;
typedef struct { struct { struct List list; } objects; } BackdropInfo;

@FUNCTION@

// Icons by name, given in the order they should have after the sort
static void check(const char *what, BackdropObject *icons, int count, BOOL horiz)
{
	BackdropInfo info;
	struct Node tail;
	int a;

	// List them backwards, so that the input order does not help
	memset(&tail, 0, sizeof(tail));
	for (a = count - 1; a > 0; a--)
		icons[a].node.ln_Succ = &icons[a - 1].node;
	icons[0].node.ln_Succ = &tail;
	info.objects.list.lh_Head = &icons[count - 1].node;

	for (a = 0; a < count; a++)
		icons[a].value = (icons[a].flags & BDOF_NO_POSITION) ? SORT_VALUE_NONE : SORT_VALUE_PENDING;
	backdrop_position_values(&info, horiz);

	for (a = 1; a < count; a++)
	{
		if (icons[a - 1].value >= icons[a].value)
		{
			printf("%s: %c (%lx) is not before %c (%lx)\n",
				   what, icons[a - 1].name, icons[a - 1].value, icons[a].name, icons[a].value);
			assert(0);
		}
	}
}

#define ICON(n, x, y, w, h) {{0, 0}, 0, {x, y, w, h}, 0, n}
#define CHECK(what, icons, horiz) check(what, icons, sizeof(icons) / sizeof(icons[0]), horiz)

int main(void)
{
	// The row in the second photo of issue #315: images aligned at the bottom
	BackdropObject row[] = {ICON('a', 10, 45, 40, 24), ICON('b', 100, 53, 80, 16), ICON('c', 200, 21, 48, 48),
							ICON('d', 300, 7, 48, 62), ICON('e', 10, 90, 40, 24), ICON('f', 100, 98, 80, 16)};
	// Columns of centred images, wide and narrow
	BackdropObject column[] = {ICON('a', 33, 7, 40, 24), ICON('b', 3, 60, 100, 16), ICON('c', 37, 110, 32, 32),
							   ICON('d', 120, 7, 100, 16), ICON('e', 150, 50, 40, 24)};
	// Columns placed by hand, aligned at the left or right edge
	BackdropObject left[] = {ICON('a', 5, 7, 32, 24), ICON('b', 5, 60, 100, 16), ICON('c', 7, 110, 40, 32)};
	BackdropObject right[] = {ICON('a', 73, 7, 32, 24), ICON('b', 5, 60, 100, 16), ICON('c', 65, 110, 40, 32)};
	// Scrolled window: positions left of and above the origin
	BackdropObject negative[] = {ICON('a', -60, -40, 40, 24), ICON('b', 10, -40, 40, 24), ICON('c', -60, 20, 40, 24)};
	// No image, and two icons without a size at the same edge
	BackdropObject empty[] = {ICON('a', 0, 0, 0, 0), ICON('b', 20, 0, 0, 0), ICON('c', 0, 30, 0, 0)};
	// Not placed yet: after all others
	BackdropObject unplaced[] = {ICON('a', 10, 10, 40, 24), ICON('b', 300, 200, 40, 24), ICON('c', 0, 0, 40, 24)};

	CHECK("row", row, 1);
	CHECK("column", column, 0);
	CHECK("left", left, 0);
	CHECK("right", right, 0);
	CHECK("negative", negative, 1);
	CHECK("empty", empty, 1);
	unplaced[2].flags = BDOF_NO_POSITION;
	CHECK("unplaced", unplaced, 1);

	printf("ok\n");
	return 0;
}
"""


LAYOUT_HARNESS = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int BOOL;
typedef unsigned short UWORD;
typedef unsigned long ULONG;
#define TRUE 1
#define FALSE 0
#define BDOF_NO_POSITION 1
#define BDOF_NO_LABEL 2
#define ENVF_DESKTOP_ROWS 1
#define CLEANUPF_BY_POSITION 4
#define ICON_LABEL_SPACE 2
#define CLEANUP_START_X 3
#define CLEANUP_START_Y 7
#define SCRI_LORES 1
#define ICONPOSF_APPICONS (1 << 0)
#define ICONPOSF_DISKS (1 << 1)
#define ICONPOSF_LISTERS (1 << 2)
#define ICONPOSF_GROUPS (1 << 3)
#define ICONPOSF_LEFTOUTS (1 << 4)
#define RECTWIDTH(r) ((r)->MaxX - (r)->MinX + 1)
#define RECTHEIGHT(r) ((r)->MaxY - (r)->MinY + 1)
#define AllocVec(size, flags) malloc(size)
#define FreeVec free
#define lock_listlock(l, e)
#define unlock_listlock(l)

struct Node { struct Node *ln_Succ, *ln_Pred; };
struct List { struct Node *lh_Head; };
struct MinList { struct Node *mlh_Head; };
struct IBox { short Left, Top, Width, Height; };
struct Rectangle { short MinX, MinY, MaxX, MaxY; };
typedef struct
{
	struct Node node;
	unsigned long flags;
	struct IBox pos;
	unsigned long type, value;
	short width, label_h;
} BackdropObject;
typedef struct { struct { struct List list; } objects; struct Rectangle size; } BackdropInfo;
typedef struct { struct Node ip_Node; unsigned long ip_Flags; struct IBox ip_Area; } iconpos_data;

static struct { long env_icon_space_x, env_icon_space_y, env_icon_grid_x, env_icon_grid_y; unsigned long env_flags; } env;
static struct { void *pad; __typeof__(env) *env; } environment_data = {0, &env}, *environment = &environment_data;
static struct { int screen_info; } gui_data, *GUI = &gui_data;

static struct Node tail;
static BackdropObject icons[40];
static iconpos_data areas[4];
static struct MinList area_list;
static BackdropInfo info = {.size = {0, 0, 639, 479}};
static int icon_count, area_count;

static BOOL backdrop_cleanup_eligible(BackdropObject *object, UWORD flags) { (void)object; (void)flags; return TRUE; }
static BOOL backdrop_cleanup_use_rows(BackdropInfo *i) { (void)i; return env.env_flags & ENVF_DESKTOP_ROWS; }
static ULONG get_list_type(BackdropObject *object) { return object->type; }
static void backdrop_icon_image_size(BackdropObject *object, short *w, short *h) { (void)w; *h = object->pos.Height; }
static void backdrop_icon_size(BackdropInfo *i, BackdropObject *object, short *w, short *h)
{
	(void)i;
	*w = object->width;
	*h = object->pos.Height + ICON_LABEL_SPACE + object->label_h;
}
static void backdrop_check_grid(long *x, long *y)
{
	if (x && *x > 0) *x = (*x + env.env_icon_grid_x - 1) / env.env_icon_grid_x * env.env_icon_grid_x;
	if (y && *y > 0) *y = (*y + env.env_icon_grid_y - 1) / env.env_icon_grid_y * env.env_icon_grid_y;
}
static struct MinList *backdrop_build_poslist(BackdropInfo *i, ULONG flags)
{
	int a;

	(void)i; (void)flags;
	for (a = 0; a < area_count; a++)
		areas[a].ip_Node.ln_Succ = (a + 1 < area_count) ? &areas[a + 1].ip_Node : &tail;
	area_list.mlh_Head = &areas[0].ip_Node;
	return (area_count) ? &area_list : 0;
}
static void backdrop_free_poslist(struct MinList *list) { (void)list; }

@FUNCTIONS@

static void reset(BOOL rows)
{
	memset(icons, 0, sizeof(icons));
	icon_count = area_count = 0;
	env.env_icon_space_x = 10;
	env.env_icon_space_y = 6;
	env.env_icon_grid_x = env.env_icon_grid_y = 1;
	env.env_flags = (rows) ? ENVF_DESKTOP_ROWS : 0;
}
static void add(unsigned long type, short w, short h, short full)
{
	BackdropObject *o = &icons[icon_count++];

	o->type = type;
	o->pos.Width = w;
	o->pos.Height = h;
	o->width = (full > w) ? full : w;
	o->label_h = 10;
	o->flags = BDOF_NO_POSITION;
}
static void area(unsigned long type, short x, short y, short w, short h)
{
	areas[area_count].ip_Flags = type;
	areas[area_count++].ip_Area = (struct IBox){x, y, w, h};
}
static struct Rectangle extent(int a)
{
	struct Rectangle r;

	r.MinX = icons[a].pos.Left + ((icons[a].pos.Width - icons[a].width) >> 1);
	r.MaxX = r.MinX + icons[a].width - 1;
	r.MinY = icons[a].pos.Top;
	r.MaxY = r.MinY + icons[a].pos.Height + ICON_LABEL_SPACE + icons[a].label_h - 1;
	return r;
}
static BOOL inside(int a, short x, short y, short w, short h)
{
	struct Rectangle r = extent(a);

	return r.MinX >= x && r.MinY >= y && r.MaxX < x + w && r.MaxY < y + h;
}

static int by_value(const void *a, const void *b)
{
	const BackdropObject *x = *(BackdropObject *const *)a, *y = *(BackdropObject *const *)b;

	return (x->value != y->value) ? ((x->value > y->value) ? 1 : -1) : (x > y) - (x < y);
}

// Lay out the icons, sorted by position like backdrop_cleanup() does for
// Clean Up, or in the order they were added. Every icon is placed, and none
// covers another
static void run_flags(UWORD flags)
{
	BackdropObject *list[40];
	int a, b;

	for (b = 0; b < 2; b++)
	{
		for (a = 0; a < icon_count; a++)
		{
			if (!b)
			{
				list[a] = &icons[a];
				icons[a].value = (icons[a].flags & BDOF_NO_POSITION) ? SORT_VALUE_NONE : SORT_VALUE_PENDING;
			}
		}
		if (b && flags & CLEANUPF_BY_POSITION)
		{
			backdrop_position_values(&info, backdrop_cleanup_use_rows(&info));
			qsort(list, icon_count, sizeof(list[0]), by_value);
		}
		for (a = 0; a < icon_count; a++)
			list[a]->node.ln_Succ = (a + 1 < icon_count) ? &list[a + 1]->node : &tail;
		info.objects.list.lh_Head = (icon_count) ? &list[0]->node : &tail;
	}
	assert(backdrop_cleanup_desktop(&info, flags) == (icon_count > 0));
	for (a = 0; a < icon_count; a++)
	{
		struct Rectangle p = extent(a);

		assert(!(icons[a].flags & BDOF_NO_POSITION));
		assert(p.MinX >= 0 && p.MinY >= 0);
		for (b = 0; b < a; b++)
		{
			struct Rectangle q = extent(b);

			assert(p.MaxX < q.MinX || q.MaxX < p.MinX || p.MaxY < q.MinY || q.MaxY < p.MinY);
		}
	}
}

static void run(void) { run_flags(CLEANUPF_BY_POSITION); }

// Cleaning up again moves nothing
static void run_again(void)
{
	struct IBox old[40];
	int a;

	for (a = 0; a < icon_count; a++)
		old[a] = icons[a].pos;
	run();
	for (a = 0; a < icon_count; a++)
		assert(!memcmp(&old[a], &icons[a].pos, sizeof(old[a])));
}

int main(void)
{
	int rows, a, b, n;

	for (rows = 0; rows < 2; rows++)
	{
		// Nothing to place
		reset(rows);
		area(ICONPOSF_DISKS, 0, 0, 100, 100);
		run();

		// No areas: one line, along the top or down the left side
		reset(rows);
		for (a = 0; a < 5; a++)
			add(ICONPOSF_DISKS, 40 + a * 5, 30 + a * 5, 50);
		run();
		for (a = 1; a < 5; a++)
			assert((rows) ? icons[a].pos.Left > icons[a - 1].pos.Left : icons[a].pos.Top > icons[a - 1].pos.Top);
		assert(inside(4, 0, 0, (rows) ? 640 : 80, (rows) ? 90 : 480));

		// Icon windows use rows and have no areas
		if (rows)
		{
			assert(backdrop_cleanup_objects_rows(&info, 0) == 1);
			assert(icons[4].pos.Left > icons[3].pos.Left);
		}

		// An area along the top for the disks. It holds one line of icons,
		// so the disks are in a row in both modes.
		reset(rows);
		area(ICONPOSF_DISKS, 100, 0, 500, 70);
		for (a = 0; a < 10; a++)
			add((a & 1) ? ICONPOSF_LEFTOUTS : ICONPOSF_DISKS, 40, 30, 50);
		run();
		for (a = 0; a < 10; a += 2)
			assert(inside(a, 100, 0, 500, 70));
		for (a = 2; a < 10; a += 2)
			assert(icons[a].pos.Left > icons[a - 2].pos.Left);

		// An area on the right
		reset(rows);
		area(ICONPOSF_DISKS | ICONPOSF_LEFTOUTS, 560, 20, 80, 460);
		for (a = 0; a < 6; a++)
			add(ICONPOSF_DISKS, 40, 30, 50);
		run();
		for (a = 0; a < 6; a++)
			assert(inside(a, 560, 20, 80, 460));

		// More icons than fit: the second area, then the window
		reset(rows);
		area(ICONPOSF_DISKS, 0, 0, 130, 60);
		area(ICONPOSF_DISKS, 200, 0, 130, 60);
		for (a = 0; a < 8; a++)
			add(ICONPOSF_DISKS, 40, 30, 50);
		run();
		for (a = 0; a < 8; a++)
		{
			assert(inside(a, 0, 0, 130, 60) == (a < 2));
			assert(a >= 4 || inside(a, 200, 0, 130, 60) == (a >= 2));
		}

		// Two areas in one place, and an area smaller than its icon
		reset(rows);
		area(ICONPOSF_DISKS, 0, 0, 300, 200);
		area(ICONPOSF_LEFTOUTS, 0, 0, 300, 200);
		area(ICONPOSF_GROUPS, 400, 300, 40, 40);
		for (a = 0; a < 6; a++)
			add((a & 1) ? ICONPOSF_LEFTOUTS : ICONPOSF_DISKS, 40, 30, 50);
		add(ICONPOSF_GROUPS, 64, 64, 70);
		run();
		assert(inside(6, 400, 300, 100, 120));

		// An icon that is too wide for an area does not keep others out
		reset(rows);
		area(ICONPOSF_DISKS, 560, 0, 80, 200);
		add(ICONPOSF_DISKS, 100, 30, 100);
		add(ICONPOSF_DISKS, 40, 30, 40);
		run();
		assert(!inside(0, 560, 0, 80, 200) && inside(1, 560, 0, 80, 200));
		run_again();

		// The area keeps its icon when another one comes first
		reset(rows);
		area(ICONPOSF_DISKS, 560, 0, 80, 60);
		add(ICONPOSF_DISKS, 40, 30, 40);
		add(ICONPOSF_DISKS, 40, 30, 40);
		run();
		assert(inside(0, 560, 0, 80, 60) && !inside(1, 560, 0, 80, 60));
		run_again();
	}

	// Any mix of icons, areas, spacing and grid
	srand(315);
	for (n = 0; n < 20000; n++)
	{
		reset(n & 1);
		env.env_icon_space_x = 1 + rand() % 20;
		env.env_icon_space_y = 1 + rand() % 20;
		env.env_icon_grid_x = 1 + rand() % 30;
		env.env_icon_grid_y = 1 + rand() % 30;
		for (a = rand() % 4; a > 0; a--)
		{
			int x = rand() % 600, y = rand() % 440, w = 40 + rand() % 600, h = 40 + rand() % 440;

			w = (x + w > 640) ? 640 - x : w;
			h = (y + h > 480) ? 480 - y : h;
			area(1 + rand() % 31, x, y, w, h);
		}
		for (a = 1 + rand() % 39; a > 0; a--)
		{
			add(1 << (rand() % 5), 16 + rand() % 90, 10 + rand() % 90, rand() % 140);
			icons[icon_count - 1].label_h = 8 + rand() % 40;
		}
		if (n & 2)
			run_flags(0);
		else
			run();
	}

	// Three areas side by side and room for the other icons: a second Clean Up
	// moves nothing
	for (n = 0; n < 20000; n++)
	{
		struct IBox saved[3];

		reset(n & 1);
		info.size.MaxX = 1919;
		info.size.MaxY = 1079;
		env.env_icon_space_x = 1 + rand() % 20;
		env.env_icon_space_y = 1 + rand() % 20;
		env.env_icon_grid_x = 1 + rand() % 30;
		env.env_icon_grid_y = 1 + rand() % 30;
		for (a = 0; a < 3; a++)
		{
			saved[a] = (struct IBox){a * 400 + rand() % 100, rand() % 300, 40 + rand() % 150, 40 + rand() % 300};
			area(1 + rand() % 31, saved[a].Left, saved[a].Top, saved[a].Width, saved[a].Height);
		}
		for (a = 1 + rand() % 25; a > 0; a--)
		{
			add(1 << (rand() % 5), 16 + rand() % 60, 10 + rand() % 60, rand() % 90);
			icons[icon_count - 1].label_h = 8 + rand() % 20;
			icons[icon_count - 1].flags = 0;
			icons[icon_count - 1].pos.Left = rand() % 1800;
			icons[icon_count - 1].pos.Top = rand() % 1000;
		}
		run();
		for (b = 0; b < 3; b++)
		{
			for (a = 0; a < 3; a++)
				areas[a].ip_Area = saved[a];
			run_again();
		}
	}

	printf("ok\n");
	return 0;
}
"""


def run_harness(harness, marker, pattern):
    source = ARRANGE_C.read_text(encoding="latin-1")
    match = re.search(pattern, source, re.S)
    if not match:
        raise AssertionError("Could not find the code under test in backdrop_arrange.c")

    with tempfile.TemporaryDirectory() as tmpdir:
        src = Path(tmpdir) / "harness.c"
        binary = Path(tmpdir) / "harness"
        src.write_text(harness.replace(marker, match.group(0)), encoding="utf-8")
        subprocess.run(
            ["cc", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(src), "-o", str(binary)],
            check=True,
        )
        return subprocess.run([str(binary)], capture_output=True, text=True, timeout=120)


@unittest.skipUnless(shutil.which("cc"), "needs a host C compiler")
class CleanupLayoutTests(unittest.TestCase):
    def check(self, *args):
        result = run_harness(*args)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_icons_keep_their_order(self):
        self.check(
            HARNESS,
            "@FUNCTION@",
            r"#define SORT_VALUE_PENDING.*?\nstatic void backdrop_position_values\(.*?\n\}\n",
        )

    def test_desktop_layout(self):
        self.check(
            LAYOUT_HARNESS,
            "@FUNCTIONS@",
            r"// Values of icons that are not in a line yet.*?(?=// Uniform-grid cleanup)",
        )


if __name__ == "__main__":
    unittest.main()
