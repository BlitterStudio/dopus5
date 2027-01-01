/*

Directory Opus 5
Original APL release version 5.82
Copyright 1993-2012 Jonathan Potter & GP Software

This program is free software; you can redistribute it and/or
modify it under the terms of the AROS Public License version 1.1.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
AROS Public License for more details.

The release of Directory Opus 5 under the GPL in NO WAY affects
the existing commercial status of Directory Opus for Windows.

For more information on Directory Opus for Windows please see:

				 http://www.gpsoft.com.au

*/

#include "dopus.h"
#include "iconpos.h"

// Position an icon
void backdrop_icon_position(BackdropInfo *info, BackdropObject *icon, short x, short y)
{
	// Set position
	icon->pos.Left = x;
	icon->pos.Top = y;
	icon->flags &= ~BDOF_NO_POSITION;

	// If a backdrop window, check if object off screen now
	if (info->window->Flags & WFLG_BACKDROP)
	{
		// Do bounds check, adjust position if necessary
		if (icon->pos.Left + icon->pos.Width + 4 > info->window->Width)
			icon->pos.Left = info->window->Width - icon->pos.Width - 4;
		if (icon->pos.Left < 4)
			icon->pos.Left = 4;
		if (icon->pos.Top + icon->pos.Height + 3 > info->window->Height)
			icon->pos.Top = info->window->Height - icon->pos.Height - 3;
		if (icon->pos.Top < 3)
			icon->pos.Top = 3;
	}
}

// See if Clean Up fills rows in this window. Icon windows and groups always
// do; the main desktop fills columns unless the user asked for rows.
static BOOL backdrop_cleanup_use_rows(BackdropInfo *info)
{
	return (BOOL)(!(info->flags & BDIF_MAIN_DESKTOP) || (environment->env->env_flags & ENVF_DESKTOP_ROWS));
}

// Clean up object positions
BOOL backdrop_cleanup(BackdropInfo *info, short type, UWORD flags)
{
	struct Rectangle rect, *rect_ptr = 0;
	BOOL align = 0;
	short sort_type;

	// Check list is not empty
	if (IsListEmpty(&info->objects.list))
		return 0;

	// If flag is set, see if control is down; if so, we want to align
	if (flags & CLEANUPF_ALIGN_OK && PeekQualifier() & IEQUALIFIER_CONTROL)
		align = 1;

	// Lock backdrop list
	lock_listlock(&info->objects, 1);

	// Default ("Cleanup", type==BSORT_NORM) sorts by current position. The
	// row-fill layout walks icons row-major, so when we're going to use it
	// (and not aligning a selection rect) ask for horizontal weighting so
	// icons that already shared a row stay together. The column-fill paths
	// keep vertical weighting.
	sort_type = type;
	if (!align && type == BSORT_NORM && backdrop_cleanup_use_rows(info))
		sort_type = BSORT_HORIZ;

	// Sort objects according to type
	backdrop_sort_objects(info, sort_type, align);
	if (sort_type < BSORT_NAME)
		flags |= CLEANUPF_BY_POSITION;

	// Aligning?
	if (align)
	{
		BackdropObject *object, *last = 0;

		// First icon must be selected
		object = (BackdropObject *)info->objects.list.lh_Head;
		if (object->state)
		{
			// Get rectangle to size within; top-left is first icon
			rect.MinX = object->show_rect.MinX;	 // objects are centered in show area
			rect.MinY = object->pos.Top;

			// Find last selected icon
			for (; object->node.ln_Succ && object->state;
				 last = object, object = (BackdropObject *)object->node.ln_Succ)
				;

			// Got last?
			if (last)
			{
				// Bottom-right is last icon
				rect.MaxX = last->pos.Left + last->pos.Width - 1;
				rect.MaxY = last->pos.Top + last->pos.Height - 1;
			}

			// Set pointer
			rect_ptr = &rect;
		}
	}

	// Unlock backdrop list
	unlock_listlock(&info->objects);

	// Cleanup objects
	if (backdrop_cleanup_objects(info, rect_ptr, flags) && !(flags & CLEANUPF_CHECK_POS))
	{
		// Show icons
		backdrop_show_objects(info, BDSF_CLEAR | BDSF_RECALC);
		return 1;
	}

	return 0;
}

// Get image-only dimensions for an icon (no label, but borders included)
// width  = icon image width incl. border (does not include text label)
// height = icon image height incl. border (does not include text label)
static void backdrop_icon_image_size(BackdropObject *object, short *width, short *height)
{
	short w, h;

	// Base dimensions are the icon image rectangle (without border)
	w = object->pos.Width;
	h = object->pos.Height;

	// Add border space if this icon uses one
	if (backdrop_icon_border(object))
	{
		w += ICON_BORDER_X * 2;
		h += ICON_BORDER_Y_TOP + ICON_BORDER_Y_BOTTOM - 2;
	}

	if (width)
		*width = w;
	if (height)
		*height = h;
}

// Test whether a backdrop object should participate in cleanup placement.
static BOOL backdrop_cleanup_eligible(BackdropObject *object, UWORD flags)
{
	if (object->flags & BDOF_LOCKED)
		return FALSE;

	// CHECK_POS mode only places icons that don't have a saved position yet
	if ((flags & CLEANUPF_CHECK_POS) && !(object->flags & BDOF_NO_POSITION))
		return FALSE;

	return TRUE;
}

// See if any icon in the window already has a position
static BOOL backdrop_cleanup_positioned(BackdropInfo *info)
{
	BackdropObject *object;
	BOOL found = FALSE;

	lock_listlock(&info->objects, 0);
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		if (!(object->flags & BDOF_NO_POSITION))
		{
			found = TRUE;
			break;
		}
	}
	unlock_listlock(&info->objects);
	return found;
}

// Values of icons that are not in a line yet, and of icons to leave out
#define SORT_VALUE_PENDING 0xfffffffe
#define SORT_VALUE_NONE 0xffffffff

// Set the position-sorting values of the icons marked SORT_VALUE_PENDING. Icons are grouped into lines (rows if
// horiz is set, otherwise columns) and ordered within their line. Two icons
// share a line if the centre of one is level with the other, so the order
// holds for icons of different sizes, whether they are centred on the line or
// aligned at one edge.
static void backdrop_position_values(BackdropInfo *info, BOOL horiz)
{
	BackdropObject *object, *first;
	unsigned long line;

	// Build a line at a time
	for (line = 0;; line++)
	{
		long first_pos = 0, first_mid, first_end;

		// The line starts at the topmost (or leftmost) icon left
		first = 0;
		for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
			 object = (BackdropObject *)object->node.ln_Succ)
		{
			long pos = (horiz) ? object->pos.Top : object->pos.Left;

			if (object->value != SORT_VALUE_PENDING)
				continue;
			if (!first || pos < first_pos)
			{
				first = object;
				first_pos = pos;
			}
		}

		// All done?
		if (!first)
			break;

		first_mid = first_pos + (((horiz) ? first->pos.Height : first->pos.Width) >> 1);
		first_end = first_pos + ((horiz) ? first->pos.Height : first->pos.Width);

		// Add the icons on this line
		for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
			 object = (BackdropObject *)object->node.ln_Succ)
		{
			long pos, mid, across;

			if (object->value != SORT_VALUE_PENDING)
				continue;

			pos = (horiz) ? object->pos.Top : object->pos.Left;
			mid = pos + (((horiz) ? object->pos.Height : object->pos.Width) >> 1);
			if (pos > first_mid && mid >= first_end)
				continue;

			// Centre along the line; biased, as positions can be negative
			across = (horiz) ? object->pos.Left + (object->pos.Width >> 1) : object->pos.Top + (object->pos.Height >> 1);
			object->value = (line << 16) | ((across + 0x8000) & 0xffff);
		}
	}
}

// Size of one icon for the cleanup
typedef struct
{
	BackdropObject *object;
	short width;	// Full width (image or label)
	short image_h;	// Image height, borders included
	short label_h;	// Label height, -1 for no label
	short left;		// New position of the image
	short top;
} CleanupCell;

// Working data for the cleanup
typedef struct
{
	CleanupCell *cells;		 // Icons to place
	CleanupCell *sub;		 // Icons for one positioning area
	long *col_x;			 // Column positions
	short *col_w;			 // Column widths
	long count;				 // Number of icons
	long space_x;			 // Space between icons
	long space_y;
	long win_w;				 // Window size
	long win_h;
	struct IBox *used;		 // Space taken by the icons of each positioning area
	struct IBox *reserved;	 // The same, with the whole area
	struct IBox *taken;		 // Space to keep clear: one of the two above
	long taken_count;
} CleanupWork;

// Height of an icon with its label
static long backdrop_cleanup_cell_height(long image_h, long label_h)
{
	return (label_h > -1) ? image_h + ICON_LABEL_SPACE + label_h : image_h;
}

// Get the size of every icon to place. The backdrop list must be locked.
// Returns FALSE if out of memory.
static BOOL backdrop_cleanup_get_cells(BackdropInfo *info, UWORD flags, long area_count, CleanupWork *work)
{
	BackdropObject *object;
	CleanupCell *cell;
	short icon_width, icon_height;

	memset(work, 0, sizeof(*work));

	// Count the icons to place
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		if (backdrop_cleanup_eligible(object, flags))
			++work->count;
	}

	// Nothing to do?
	if (!work->count)
		return TRUE;

	// Everything in one block
	if (!(work->col_x = AllocVec(work->count * (sizeof(long) + sizeof(CleanupCell) * 2 + sizeof(short)) +
									 area_count * sizeof(struct IBox) * 2,
								 0)))
		return FALSE;
	work->cells = (CleanupCell *)(work->col_x + work->count);
	work->sub = work->cells + work->count;
	work->used = (struct IBox *)(work->sub + work->count);
	work->reserved = work->used + area_count;
	work->col_w = (short *)(work->reserved + area_count);
	work->taken = work->used;

	// Spacing between icons (account for screen ratio for X)
	work->space_x = environment->env->env_icon_space_x;
	if (GUI->screen_info & SCRI_LORES)
		work->space_x <<= 1;
	work->space_y = environment->env->env_icon_space_y;

	// Window size
	work->win_w = RECTWIDTH(&info->size);
	work->win_h = RECTHEIGHT(&info->size);

	// Get the size of every icon
	for (object = (BackdropObject *)info->objects.list.lh_Head, cell = work->cells; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		if (!backdrop_cleanup_eligible(object, flags))
			continue;

		backdrop_icon_size(info, object, &icon_width, &icon_height);
		cell->object = object;
		cell->width = icon_width;
		backdrop_icon_image_size(object, 0, &cell->image_h);
		cell->label_h = -1;
		if (!(object->flags & BDOF_NO_LABEL))
		{
			cell->label_h = icon_height - cell->image_h - ICON_LABEL_SPACE;
			if (cell->label_h < 0)
				cell->label_h = 0;
		}
		++cell;
	}
	return TRUE;
}

// The functions below lay out icons in a box (the window, or a positioning
// area), and store the positions in the cells. They return FALSE if the icons
// do not fit, unless "last" is set. An icon that is larger than the box may
// stick out if it is the first in its row or column, but not out of the window.

// Row-based cleanup. Icons fill rows left-to-right. Each column is as wide as
// its widest icon and each row as tall as its tallest icon, so a single large
// icon does not spread out all the others. Icon images are bottom-aligned
// within their row so the labels of a row share a baseline.
static BOOL backdrop_cleanup_table(CleanupWork *work, CleanupCell *cells, long count, struct IBox *box, BOOL last)
{
	long *col_x = work->col_x;
	short *col_w = work->col_w;
	long cols, num, col, row_start;
	long usable_width, min_width = 0x7fff;
	long row_top;

	// Get the narrowest icon
	for (num = 0; num < count; num++)
	{
		if (cells[num].width < min_width)
			min_width = cells[num].width;
	}

	// Row width budget: visible area minus the start margin on both sides
	usable_width = box->Width - (CLEANUP_START_X * 2);

	// No more columns than the narrowest icons would allow
	cols = (min_width + work->space_x > 0) ? (usable_width + work->space_x) / (min_width + work->space_x) : count;
	if (cols > count)
		cols = count;

	// Find the most columns that fit
	for (; cols > 1; cols--)
	{
		// Widest icon in each column
		for (col = 0; col < cols; col++)
			col_w[col] = 0;
		for (num = 0; num < count; num++)
		{
			if (cells[num].width > col_w[num % cols])
				col_w[num % cols] = cells[num].width;
		}

		// Column positions, snapped to the icon grid
		col_x[0] = CLEANUP_START_X;
		for (col = 1; col < cols; col++)
		{
			col_x[col] = col_x[col - 1] + col_w[col - 1] + work->space_x;
			backdrop_check_grid(&col_x[col], 0);
		}

		// Does the last column fit?
		if (col_x[cols - 1] + col_w[cols - 1] <= CLEANUP_START_X + usable_width)
			break;
	}

	// One column: as wide as the widest icon
	if (cols < 2)
	{
		cols = 1;
		col_x[0] = CLEANUP_START_X;
		col_w[0] = 0;
		for (num = 0; num < count; num++)
		{
			if (cells[num].width > col_w[0])
				col_w[0] = cells[num].width;
		}

		// Too wide for the area, and for the window?
		if (!last && CLEANUP_START_X + col_w[0] > box->Width && box->Left + CLEANUP_START_X + col_w[0] > work->win_w)
			return FALSE;
	}

	// Place the icons a row at a time
	row_top = CLEANUP_START_Y;
	for (row_start = 0; row_start < count; row_start += cols)
	{
		short image_h = 0, label_h = -1;
		long row_bottom;

		// Tallest image and label in this row
		for (num = row_start; num < count && num < row_start + cols; num++)
		{
			if (cells[num].image_h > image_h)
				image_h = cells[num].image_h;
			if (cells[num].label_h > label_h)
				label_h = cells[num].label_h;
		}

		// Does the row fit?
		row_bottom = row_top + backdrop_cleanup_cell_height(image_h, label_h);
		if (!last && row_bottom > box->Height && (row_start > 0 || box->Top + row_bottom > work->win_h))
			return FALSE;

		// Place the icons of this row
		for (num = row_start; num < count && num < row_start + cols; num++)
		{
			col = num - row_start;

			// Centre the image horizontally in its column
			cells[num].left = box->Left + col_x[col] + ((col_w[col] - cells[num].object->pos.Width) >> 1);

			// Bottom-align the image so the labels of the row line up
			cells[num].top = box->Top + row_top + (image_h - cells[num].image_h);
		}

		// Next row
		row_top = row_bottom + work->space_y;
		backdrop_check_grid(0, &row_top);
	}

	return TRUE;
}

// See if a place in a box must be kept clear. Returns what is there.
static struct IBox *backdrop_cleanup_taken(CleanupWork *work, struct IBox *box, long x, long y, long width, long height)
{
	long num;

	// Taken space is relative to the window
	x += box->Left;
	y += box->Top;

	for (num = 0; num < work->taken_count; num++)
	{
		struct IBox *taken = &work->taken[num];

		if (taken->Width > 0 && x < taken->Left + taken->Width + work->space_x &&
			x + width + work->space_x > taken->Left && y < taken->Top + taken->Height + work->space_y &&
			y + height + work->space_y > taken->Top)
			return taken;
	}
	return 0;
}

// Row-based cleanup around space that is taken. This needs cells of one size.
static BOOL backdrop_cleanup_rows_around(CleanupWork *work,
										 CleanupCell *cells,
										 long count,
										 struct IBox *box,
										 BOOL last)
{
	long num, x = CLEANUP_START_X, y = CLEANUP_START_Y;
	long width = 0, image_h = 0, label_h = -1, height;

	// Get cell size
	for (num = 0; num < count; num++)
	{
		if (cells[num].width > width)
			width = cells[num].width;
		if (cells[num].image_h > image_h)
			image_h = cells[num].image_h;
		if (cells[num].label_h > label_h)
			label_h = cells[num].label_h;
	}
	height = backdrop_cleanup_cell_height(image_h, label_h);

	// Too wide for the area, and for the window?
	if (!last && CLEANUP_START_X + width > box->Width && box->Left + CLEANUP_START_X + width > work->win_w)
		return FALSE;

	for (num = 0; num < count;)
	{
		struct IBox *taken;

		// End of the row?
		if (x > CLEANUP_START_X && x + width > box->Width - CLEANUP_START_X)
		{
			x = CLEANUP_START_X;
			y += height + work->space_y;
			backdrop_check_grid(0, &y);
		}

		// End of the area?
		if (!last && y + height > box->Height && (y > CLEANUP_START_Y || box->Top + y + height > work->win_h))
			return FALSE;

		// Step over icons that are there already
		if ((taken = backdrop_cleanup_taken(work, box, x, y, width, height)))
		{
			x = taken->Left + taken->Width - box->Left + work->space_x;
			backdrop_check_grid(&x, 0);
			continue;
		}

		// Centred in the cell, with the labels of a row on one line
		cells[num].left = box->Left + x + ((width - cells[num].object->pos.Width) >> 1);
		cells[num].top = box->Top + y + (image_h - cells[num].image_h);
		++num;

		// Next cell
		x += width + work->space_x;
		backdrop_check_grid(&x, 0);
	}

	return TRUE;
}

// Column-based cleanup. Icons fill columns top-to-bottom, and are centred
// within their column. Each column is as wide as its widest icon.
static BOOL backdrop_cleanup_columns(CleanupWork *work, CleanupCell *cells, long count, struct IBox *box, BOOL last)
{
	long num, x = CLEANUP_START_X, max_width = 0;

	// Get the widest icon
	for (num = 0; num < count; num++)
	{
		if (cells[num].width > max_width)
			max_width = cells[num].width;
	}

	// Place a column at a time
	for (num = 0; num < count;)
	{
		long col_start = num, width = 0, next_x = 0, y = CLEANUP_START_Y, a;

		while (num < count)
		{
			long height = backdrop_cleanup_cell_height(cells[num].image_h, cells[num].label_h);
			long new_width = (cells[num].width > width) ? cells[num].width : width;
			struct IBox *taken;

			// End of the column? An icon taller than the box goes at the top
			if (y > CLEANUP_START_Y && y + height > box->Height)
				break;

			// End of the area?
			if (!last && ((x + new_width > box->Width - CLEANUP_START_X &&
						   (x > CLEANUP_START_X || box->Left + x + new_width > work->win_w)) ||
						  (y + height > box->Height && box->Top + y + height > work->win_h)))
				return FALSE;

			// Step over icons that are there already. The column can still
			// get wider, so check for the widest icon.
			if ((taken = backdrop_cleanup_taken(work, box, x, y, max_width, height)))
			{
				long right = taken->Left + taken->Width - box->Left + work->space_x;

				if (!next_x || right < next_x)
					next_x = right;
				y = taken->Top + taken->Height - box->Top + work->space_y;
				backdrop_check_grid(0, &y);
				continue;
			}

			// Goes in this column
			cells[num].top = box->Top + y;
			width = new_width;
			++num;

			// Next position
			y += height + work->space_y;
			backdrop_check_grid(0, &y);
		}

		// Centre the icons within the column
		for (a = col_start; a < num; a++)
			cells[a].left = box->Left + x + ((width - cells[a].object->pos.Width) >> 1);

		// Next column. If nothing fitted here, go past what is in the way
		x = (num > col_start) ? x + width + work->space_x : next_x;
		backdrop_check_grid(&x, 0);
	}

	return TRUE;
}

// Move icons to their new positions
static void backdrop_cleanup_move(CleanupCell *cells, long count)
{
	for (; count > 0; count--, cells++)
	{
		cells->object->pos.Left = cells->left;
		cells->object->pos.Top = cells->top;
		cells->object->flags &= ~BDOF_NO_POSITION;
	}
}

// Row-based cleanup of a window without positioning areas. Returns -1 if out
// of memory.
static short backdrop_cleanup_objects_rows(BackdropInfo *info, UWORD flags)
{
	CleanupWork work;
	struct IBox box;
	short ret = -1;

	// Lock backdrop list for the duration of placement
	lock_listlock(&info->objects, 0);

	if (backdrop_cleanup_get_cells(info, flags, 0, &work))
	{
		ret = 0;
		if (work.count)
		{
			box.Left = box.Top = 0;
			box.Width = work.win_w;
			box.Height = work.win_h;
			backdrop_cleanup_table(&work, work.cells, work.count, &box, TRUE);
			backdrop_cleanup_move(work.cells, work.count);
			FreeVec(work.col_x);
			ret = 1;
		}
	}

	unlock_listlock(&info->objects);
	return ret;
}

// Enlarge a box so that the widest and tallest icon fit
static void backdrop_cleanup_enlarge(CleanupCell *cells, long count, struct IBox *box)
{
	short image_h = 0, label_h = -1;
	long height;

	for (; count > 0; count--, cells++)
	{
		if (CLEANUP_START_X + cells->width > box->Width)
			box->Width = CLEANUP_START_X + cells->width;
		if (cells->image_h > image_h)
			image_h = cells->image_h;
		if (cells->label_h > label_h)
			label_h = cells->label_h;
	}
	height = CLEANUP_START_Y + backdrop_cleanup_cell_height(image_h, label_h);
	if (height > box->Height)
		box->Height = height;
}

// Place icons of the main desktop in a box, in rows or columns
static BOOL backdrop_cleanup_box(CleanupWork *work, CleanupCell *cells, long count, struct IBox *box, BOOL last)
{
	struct IBox reach = *box;

	if (!count)
		return TRUE;
	if (!(environment->env->env_flags & ENVF_DESKTOP_ROWS))
		return backdrop_cleanup_columns(work, cells, count, box, last);

	// An icon can be larger than the box
	backdrop_cleanup_enlarge(cells, count, &reach);
	if (backdrop_cleanup_taken(work, box, 0, 0, reach.Width, reach.Height))
		return backdrop_cleanup_rows_around(work, cells, count, box, last);
	return backdrop_cleanup_table(work, cells, count, box, last);
}

// Sort icons by the positions they have on the screen now
static void backdrop_cleanup_sort(BackdropInfo *info, CleanupCell *cells, long count)
{
	BackdropObject *object;
	long a, b;

	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
		object->value = SORT_VALUE_NONE;
	for (a = 0; a < count; a++)
	{
		if (!(cells[a].object->flags & BDOF_NO_POSITION))
			cells[a].object->value = SORT_VALUE_PENDING;
	}
	backdrop_position_values(info, backdrop_cleanup_use_rows(info));

	for (a = 1; a < count; a++)
	{
		CleanupCell cell = cells[a];

		for (b = a; b > 0 && cells[b - 1].object->value > cell.object->value; b--)
			cells[b] = cells[b - 1];
		cells[b] = cell;
	}
}

// See if an icon is in an area now
static BOOL backdrop_cleanup_in_area(CleanupCell *cell, struct IBox *area)
{
	struct IBox *pos = &cell->object->pos;
	long left = pos->Left + ((pos->Width - cell->width) >> 1);

	return (BOOL)(!(cell->object->flags & BDOF_NO_POSITION) && left < area->Left + area->Width &&
				  left + cell->width > area->Left && pos->Top < area->Top + area->Height &&
				  pos->Top + backdrop_cleanup_cell_height(cell->image_h, cell->label_h) > area->Top);
}

// Fill a positioning area from the icons in work->sub. The first "inside" of
// them are in the area already, and keep their place. Returns the number of
// icons that fit, and moves those to the front.
static long backdrop_cleanup_fill_area(CleanupWork *work, long count, long inside, struct IBox *area)
{
	CleanupCell *sub = work->sub;
	long placed, num;
	BOOL added;

	// All of them?
	if (backdrop_cleanup_box(work, sub, count, area, FALSE))
		return count;

	// Start with the ones that are there, then add what fits. An icon that did
	// not fit can do so when others have changed the rows or columns.
	placed = (backdrop_cleanup_box(work, sub, inside, area, FALSE)) ? inside : 0;
	do
	{
		added = FALSE;
		for (num = placed; num < count; num++)
		{
			CleanupCell cell = sub[num];

			// Try this icon after the others
			memmove(&sub[placed + 1], &sub[placed], (num - placed) * sizeof(CleanupCell));
			sub[placed] = cell;
			if (backdrop_cleanup_box(work, sub, placed + 1, area, FALSE))
			{
				++placed;
				added = TRUE;
			}

			// Put it back
			else
			{
				memmove(&sub[placed], &sub[placed + 1], (num - placed) * sizeof(CleanupCell));
				sub[num] = cell;
			}
		}
	} while (added);

	// The last try can have changed the positions
	backdrop_cleanup_box(work, sub, placed, area, FALSE);
	return placed;
}

// Cleanup of the main desktop. Each icon goes to the first positioning area
// for its type that has room, in order of priority. Icons without an area, or
// that do not fit, use the rest of the window. Returns -1 if out of memory.
//
// Cleaning up a clean desktop must not move anything, so when the icons are
// sorted by position an area keeps the icons it has, and the others stay out
// of the areas as long as there is room for them elsewhere.
static short backdrop_cleanup_desktop(BackdropInfo *info, UWORD flags)
{
	CleanupWork work;
	iconpos_data *area;
	struct MinList *areas;
	struct IBox box;
	long count, area_count = 0, a, b;

	// Get positioning areas
	if ((areas = backdrop_build_poslist(
			 info, ICONPOSF_DISKS | ICONPOSF_APPICONS | ICONPOSF_LISTERS | ICONPOSF_GROUPS | ICONPOSF_LEFTOUTS)))
	{
		for (area = (iconpos_data *)areas->mlh_Head; area->ip_Node.ln_Succ;
			 area = (iconpos_data *)area->ip_Node.ln_Succ)
			++area_count;
	}

	// Lock backdrop list for the duration of placement
	lock_listlock(&info->objects, 0);

	// Get icon sizes
	if (!backdrop_cleanup_get_cells(info, flags, area_count, &work) || !work.count)
	{
		unlock_listlock(&info->objects);
		backdrop_free_poslist(areas);
		return (work.count) ? -1 : 0;
	}

	count = work.count;
	for (area = (area_count) ? (iconpos_data *)areas->mlh_Head : 0; area && area->ip_Node.ln_Succ;
		 area = (iconpos_data *)area->ip_Node.ln_Succ)
	{
		struct IBox *used = &work.used[work.taken_count], *reserved = &work.reserved[work.taken_count];
		struct Rectangle rect;
		long num = 0, inside = 0, placed;

		// The space that icons of this area can take
		for (a = 0; a < count; a++)
		{
			if (get_list_type(work.cells[a].object) & area->ip_Flags)
				work.sub[num++] = work.cells[a];
		}
		*reserved = area->ip_Area;
		backdrop_cleanup_enlarge(work.sub, num, reserved);
		num = 0;

		// Get the icons for this area, first the ones that are in it
		if (flags & CLEANUPF_BY_POSITION)
		{
			for (a = 0; a < count; a++)
			{
				if (get_list_type(work.cells[a].object) & area->ip_Flags &&
					backdrop_cleanup_in_area(&work.cells[a], reserved))
					work.sub[num++] = work.cells[a];
			}
			inside = num;
			backdrop_cleanup_sort(info, work.sub, inside);
		}
		for (a = 0; a < count; a++)
		{
			if (get_list_type(work.cells[a].object) & area->ip_Flags &&
				!(flags & CLEANUPF_BY_POSITION && backdrop_cleanup_in_area(&work.cells[a], reserved)))
				work.sub[num++] = work.cells[a];
		}

		// Lay them out
		placed = backdrop_cleanup_fill_area(&work, num, inside, &area->ip_Area);

		// Take the icons that fitted off the list
		for (a = 0, num = 0; a < count; a++)
		{
			for (b = 0; b < placed && work.sub[b].object != work.cells[a].object; b++)
				;
			if (b == placed)
				work.cells[num++] = work.cells[a];
		}
		count = num;

		// Get the space they take
		rect.MinX = rect.MinY = 0;
		rect.MaxX = rect.MaxY = -1;
		for (a = 0; a < placed; a++)
		{
			CleanupCell *cell = &work.sub[a];
			short left = cell->left + ((cell->object->pos.Width - cell->width) >> 1);
			short right = left + cell->width - 1;
			short bottom = cell->top + backdrop_cleanup_cell_height(cell->image_h, cell->label_h) - 1;

			if (!a || left < rect.MinX)
				rect.MinX = left;
			if (!a || cell->top < rect.MinY)
				rect.MinY = cell->top;
			if (!a || right > rect.MaxX)
				rect.MaxX = right;
			if (!a || bottom > rect.MaxY)
				rect.MaxY = bottom;
		}
		used->Left = rect.MinX;
		used->Top = rect.MinY;
		used->Width = RECTWIDTH(&rect);
		used->Height = RECTHEIGHT(&rect);
		++work.taken_count;

		backdrop_cleanup_move(work.sub, placed);
	}

	// The others use the rest of the window. If that is too small they can
	// have the free space in the areas.
	if (flags & CLEANUPF_BY_POSITION)
		backdrop_cleanup_sort(info, work.cells, count);
	box.Left = box.Top = 0;
	box.Width = work.win_w;
	box.Height = work.win_h;
	work.taken = work.reserved;
	if (!backdrop_cleanup_box(&work, work.cells, count, &box, FALSE))
	{
		work.taken = work.used;
		backdrop_cleanup_box(&work, work.cells, count, &box, TRUE);
	}
	backdrop_cleanup_move(work.cells, count);

	FreeVec(work.col_x);
	unlock_listlock(&info->objects);
	backdrop_free_poslist(areas);
	return 1;
}

// Uniform-grid cleanup, used to place icons that have no position yet
// (CLEANUPF_CHECK_POS) around the ones that do: icons fill rows left-to-
// right, every cell has the size of the largest icon placed, and icon
// images are bottom-aligned within the cell so all labels share a Y
// baseline.
static BOOL backdrop_cleanup_objects_grid(BackdropInfo *info, UWORD flags)
{
	BackdropObject *object;
	long start_x, start_y, off_x, off_y;
	long usable_width;
	long space_x, space_y;
	long row_top, current_x;
	short icon_width = 0, icon_height = 0;
	short cell_width = 0;
	short cell_image_h = 0;
	short cell_label_h = 0;
	short cell_height;
	BOOL any_label = FALSE;
	BOOL ret = FALSE;

	// Lock backdrop list for the duration of placement
	lock_listlock(&info->objects, 0);

	// Get drawing offset for collision tests in CHECK_POS mode
	off_x = info->size.MinX - info->offset_x;
	off_y = info->size.MinY - info->offset_y;

	// Spacing between icons (account for screen ratio for X)
	space_x = environment->env->env_icon_space_x;
	if (GUI->screen_info & SCRI_LORES)
		space_x <<= 1;
	space_y = environment->env->env_icon_space_y;

	// First pass: derive the global cell metrics from every eligible icon.
	// Using a single grid (rather than per-row) gives the consistent column
	// alignment the user expects from modern Workbench.
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		short obj_image_h;
		short obj_label_h;

		if (!backdrop_cleanup_eligible(object, flags))
			continue;

		// Full footprint (max of image and label widths + borders, full height)
		backdrop_icon_size(info, object, &icon_width, &icon_height);
		backdrop_icon_image_size(object, 0, &obj_image_h);

		// Label height = remainder after subtracting image height and the
		// label gap. Icons without a label contribute 0.
		obj_label_h = 0;
		if (!(object->flags & BDOF_NO_LABEL))
		{
			obj_label_h = icon_height - obj_image_h - ICON_LABEL_SPACE;
			if (obj_label_h < 0)
				obj_label_h = 0;
			any_label = TRUE;
		}

		if (icon_width > cell_width)
			cell_width = icon_width;
		if (obj_image_h > cell_image_h)
			cell_image_h = obj_image_h;
		if (obj_label_h > cell_label_h)
			cell_label_h = obj_label_h;
	}

	// No eligible icons? Nothing to do.
	if (cell_width == 0 || cell_image_h == 0)
	{
		unlock_listlock(&info->objects);
		return FALSE;
	}

	// Combined cell height: image band + (label gap + label band, if any
	// icon actually carries a label).
	cell_height = cell_image_h + (any_label ? ICON_LABEL_SPACE + cell_label_h : 0);

	// Row width budget: visible area minus left/right start margin so we
	// never push the rightmost icon past the edge. Snap onto the user's
	// icon-grid afterwards.
	start_x = CLEANUP_START_X;
	start_y = CLEANUP_START_Y;
	usable_width = RECTWIDTH(&info->size) - (CLEANUP_START_X * 2);
	if (usable_width < cell_width)
		usable_width = cell_width;	// at least one cell fits

	// Second pass: place icons row-major, with bottom-aligned images.
	current_x = start_x;
	row_top = start_y;

	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		short obj_image_h;

		if (!backdrop_cleanup_eligible(object, flags))
			continue;

		// Wrap to the next row if this slot would overflow. We still place
		// the very first icon in each row even if usable_width < cell_width
		// (degenerate window).
		if (current_x != start_x && current_x + cell_width > start_x + usable_width)
		{
			row_top += cell_height + space_y;
			backdrop_check_grid(0, &row_top);
			current_x = start_x;
		}

		// In CHECK_POS mode we mustn't trample existing icons. If we hit one,
		// shunt right past it and re-try this icon on the next loop step.
		if (flags & CLEANUPF_CHECK_POS)
		{
			struct Rectangle test_rect;
			BackdropObject *blocker;

			test_rect.MinX = current_x + off_x;
			test_rect.MinY = row_top + off_y;
			test_rect.MaxX = test_rect.MinX + cell_width - 1;
			test_rect.MaxY = test_rect.MinY + cell_height - 1;

			if ((blocker = backdrop_icon_in_rect(info, &test_rect)))
			{
				// Hop over the blocker; reuse the same icon next iteration
				current_x = blocker->show_rect.MaxX - off_x + space_x + 1;
				backdrop_check_grid(&current_x, 0);
				object = (BackdropObject *)object->node.ln_Pred;
				continue;
			}
		}

		// This icon's image height (without label) - used for bottom-aligning.
		backdrop_icon_image_size(object, 0, &obj_image_h);

		// Centre the icon image horizontally inside the cell so columns line
		// up regardless of individual icon image widths.
		object->pos.Left = current_x + ((cell_width - object->pos.Width) >> 1);

		// Bottom-align inside the image band: every icon's image bottom sits
		// at row_top + cell_image_h, so the labels share a baseline below.
		object->pos.Top = row_top + (cell_image_h - obj_image_h);

		// Mark this icon as freshly placed; the third pass clears NO_POSITION.
		object->flags |= BDOF_TEMP_FLAG;

		// Advance to the next column slot
		current_x += cell_width + space_x;
		backdrop_check_grid(&current_x, 0);
	}

	// Third pass: clear the temp marker and the NO_POSITION flag.
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		if (object->flags & BDOF_TEMP_FLAG)
		{
			object->flags &= ~(BDOF_TEMP_FLAG | BDOF_NO_POSITION);
			ret = TRUE;
		}
	}

	unlock_listlock(&info->objects);
	return ret;
}

// Cleanup backdrop objects
BOOL backdrop_cleanup_objects(BackdropInfo *info, struct Rectangle *rect, UWORD flags)
{
	BackdropObject *object, *col_start = 0, *last_icon = 0;
	long col_width = 0, icon_left = 0;
	long col_height = 0, icon_top = 0;
	long space_x, start_x, start_y, off_x, off_y;
	short icon_width = 0, icon_height = 0;
	BOOL align = 0, vert = 0, ret = 0, retry = 0;

	// Valid list and window?
	if (IsListEmpty(&info->objects.list) || !info->window)
		return 0;

	// flags&=~CLEANUPF_CHECK_POS;

	// No rectangle supplied?
	if (!rect)
	{
		short done = -1;

		// The main desktop has its own layout. Other windows fill rows,
		// sized to the icons in each row and column. Placing only new icons
		// (CHECK_POS) among icons that already have a position uses the
		// uniform grid, which can step around them. The code below is for
		// the CTRL+CleanUp align-selection-rectangle case.
		if (info->flags & BDIF_MAIN_DESKTOP)
			done = backdrop_cleanup_desktop(info, flags);
		else if (!(flags & CLEANUPF_CHECK_POS) || !backdrop_cleanup_positioned(info))
			done = backdrop_cleanup_objects_rows(info, flags);
		if (done >= 0)
			return (BOOL)done;
		return backdrop_cleanup_objects_grid(info, flags);
	}

	// Otherwise, we're aligning
	else
	{
		align = 1;
		start_x = rect->MinX;
		start_y = rect->MinY;

		// Vertical aligning?
		if (RECTHEIGHT(rect) > RECTWIDTH(rect))
			vert = 1;
	}

	// Get icon offset
	off_x = info->size.MinX - info->offset_x;
	off_y = info->size.MinY - info->offset_y;

	// Check coordinates against grid
	backdrop_check_grid(&start_x, &start_y);

	// Lock backdrop list
	lock_listlock(&info->objects, 0);

	// Get x space (for screen ratio)
	space_x = environment->env->env_icon_space_x;
	if (GUI->screen_info & SCRI_LORES)
		space_x <<= 1;

	// Vertical?
	if (vert)
	{
		// Get top and width of each column
		icon_top = start_y;
		col_width = RECTWIDTH(rect);
	}

	// Horizontal
	else
	{
		// Get left and height of each column
		icon_left = start_x;
		col_height = RECTHEIGHT(rect);
	}

	// Go through backdrop list
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		short end_col = 0;

		// Check object isn't locked
		if (object->flags & BDOF_LOCKED)
			continue;

		// If checking existing positions, skip objects that have a position
		if (flags & CLEANUPF_CHECK_POS && !(object->flags & BDOF_NO_POSITION))
			continue;

		// If aligning, break when we reach an unselected icon
		if (!align || object->state)
		{
			// New column?
			if (!col_start)
			{
				// Store icon at head of column
				col_start = object;

				// Vertical?
				if (vert)
				{
					// Initialise
					icon_left = start_x;
					col_height = 0;
				}

				// Horizontal
				else
				{
					// Initialise
					icon_top = start_y;
					col_width = 0;
				}
			}

			// Get icon size if we haven't already
			if (object != last_icon)
			{
				backdrop_icon_size(info, object, &icon_width, &icon_height);
				last_icon = object;
			}

			// Vertical?
			if (vert)
			{
				// Check if icon will fit horizontally
				if (icon_left + icon_width > col_width + space_x)
				{
					// If this is the first icon in the column, squeeze it in anyway
					if (col_height > 0 && !retry)
						end_col = 1;
				}
			}

			// Horizontal
			else
			{
				// Check if icon will fit vertically
				if (icon_top + icon_height > col_height + environment->env->env_icon_space_y)
				{
					// If this is the first icon in the column, squeeze it in anyway
					if (col_width > 0 && !retry)
						end_col = 1;
				}
			}

			// Otherwise, icon goes in this column
			if (!end_col)
			{
				// Check for largest icon
				if (vert)
				{
					if (icon_height > col_height)
						col_height = icon_height;
				}
				else
				{
					if (icon_width > col_width)
						col_width = icon_width;
				}

				// Checking existion positions?
				if (flags & CLEANUPF_CHECK_POS)
				{
					struct Rectangle rect;
					BackdropObject *icon;

					// Build icon rectangle
					rect.MinX = icon_left + off_x;
					rect.MinY = icon_top + off_y;
					rect.MaxX = rect.MinX + ((vert) ? icon_width : col_width) - 1;
					rect.MaxY = rect.MinY + ((vert) ? col_height : icon_height) - 1;

					// See if there's an icon there already
					if ((icon = backdrop_icon_in_rect(info, &rect)))
					{
						// Skip this position
						if (vert)
						{
							icon_left += icon_width;
							backdrop_check_grid(&icon_left, 0);
						}
						else
						{
							icon_top += icon_height + environment->env->env_icon_space_y;
							backdrop_check_grid(0, &icon_top);
						}

						// Use this icon again
						object = (BackdropObject *)object->node.ln_Pred;
						retry = 1;
						continue;
					}
				}

				// Vertical?
				if (vert)
				{
					// Store horizontal position
					object->pos.Left = icon_left;

					// Increment left position
					icon_left += icon_width;

					// Check coordinates against grid
					backdrop_check_grid(&icon_left, 0);
				}

				// Horizontal
				else
				{
					// Store icon's vertical position
					object->pos.Top = icon_top;

					// Increment top position
					icon_top += icon_height + environment->env->env_icon_space_y;

					// Check coordinates against grid
					backdrop_check_grid(0, &icon_top);
				}
			}
		}

		// Want to end
		else
		{
			// Set end flag
			end_col = 2;

			// Move back to last icon
			object = (BackdropObject *)object->node.ln_Pred;

			// If locked, or has a position, keep going
			while (object->flags & BDOF_LOCKED || (flags & CLEANUPF_CHECK_POS && !(object->flags & BDOF_NO_POSITION)))
			{
				// Get previous icon
				object = (BackdropObject *)object->node.ln_Pred;

				// Check for valid
				if (!object->node.ln_Pred)
					break;
			}
		}

		// Clear retry flag
		retry = 0;

		// Test for the last icon
		if (!end_col && object->node.ln_Succ->ln_Succ)
		{
			BackdropObject *test;
			for (test = (BackdropObject *)object->node.ln_Succ; test->node.ln_Succ;
				 test = (BackdropObject *)test->node.ln_Succ)
			{
				// Icon that can be used in cleanup? (not locked or with a position already)
				if (!(test->flags & BDOF_LOCKED) && (!(flags & CLEANUPF_CHECK_POS) || test->flags & BDOF_NO_POSITION))
					break;
			}
			if (!test->node.ln_Succ)
				end_col = 2;
		}

		// End of a column, or the last icon?
		if (end_col || !object->node.ln_Succ->ln_Succ)
		{
			BackdropObject *icon;

			// Go from column start to this icon
			for (icon = col_start; icon->node.ln_Succ; icon = (BackdropObject *)icon->node.ln_Succ)
			{
				// Check object isn't locked, or doesn't already have a position
				if (!(icon->flags & BDOF_LOCKED) && (!(flags & CLEANUPF_CHECK_POS) || icon->flags & BDOF_NO_POSITION))
				{
					// Vertical?
					if (vert)
					{
						// Center within row
						icon->pos.Top = icon_top + ((col_height - icon->pos.Height) >> 1);
					}

					// Horizontal
					else
					{
						// Center within column
						icon->pos.Left = icon_left + ((col_width - icon->pos.Width) >> 1);
					}

					// Now have a valid position
					icon->flags |= BDOF_TEMP_FLAG;
				}

				// Break if the last icon in column
				if (icon == object)
					break;
			}

			// Finished?
			if (end_col == 2)
				break;

			// Clear column pointer
			col_start = 0;

			// Vertical?
			if (vert)
			{
				// Bump column/row position
				icon_top += col_height + environment->env->env_icon_space_y;
			}

			// Horizontal
			else
			{
				// Bump column/row position
				icon_left += col_width + space_x;
			}

			// Check coordinates against grid
			backdrop_check_grid(&icon_left, &icon_top);

			// If an icon didn't fit, use it again next time
			if (end_col)
				object = (BackdropObject *)object->node.ln_Pred;
		}
	}

	// Go through entire list
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		// Temporary flag set?
		if (object->flags & BDOF_TEMP_FLAG)
		{
			// Clear temp flag and set (clear) pos flag
			object->flags &= ~(BDOF_TEMP_FLAG | BDOF_NO_POSITION);
			ret = 1;
		}
	}

	// Unlock backdrop list
	unlock_listlock(&info->objects);
	return ret;
}

// Sort objects in position order
void backdrop_sort_objects(BackdropInfo *info, short type, BOOL align)
{
	BackdropObject *object;
	struct List temp;

	// Check list is not empty
	if (IsListEmpty(&info->objects.list))
		return;

	// Set flag to indicate sort method
	if (type == BSORT_HORIZ)
		info->flags |= BDIF_LAST_SORT_HORIZ;
	else
		info->flags &= ~BDIF_LAST_SORT_HORIZ;

	// Sorting by position?
	if (type < BSORT_NAME)
	{
		// Mark the icons to sort
		for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
			 object = (BackdropObject *)object->node.ln_Succ)
			object->value = ((align && !object->state) || object->flags & BDOF_NO_POSITION) ? SORT_VALUE_NONE
																							 : SORT_VALUE_PENDING;

		backdrop_position_values(info, type == BSORT_HORIZ);
	}

	// Initialise temporary list
	NewList(&temp);

	// Lock filetype lists if sorting by type
	if (type == BSORT_TYPE)
		lock_listlock(&GUI->filetypes, FALSE);

	// Go through objects
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;)
	{
		BackdropObject *sort_object, *before_object = 0;
		BackdropObject *next = (BackdropObject *)object->node.ln_Succ;

		// If we're aligning, and object is not selected, skip over it
		if (align && !object->state)
		{
			// Get next and continue
			object = next;
			continue;
		}

		// Go through temporary list
		for (sort_object = (BackdropObject *)temp.lh_Head; sort_object->node.ln_Succ;
			 sort_object = (BackdropObject *)sort_object->node.ln_Succ)
		{
			short sort_type;

			// Initial sort type
			sort_type = type;

			// Sort by date?
			if (type == BSORT_DATE)
			{
				short res;

				// Compare dates
				if ((res = CompareDates(&object->date, &sort_object->date)) > 0)
					break;
				else if (res == 0)
					sort_type = BSORT_NAME;
			}

			// Sort by size
			else if (type == BSORT_SIZE)
			{
				// Compare sizes
				if (object->size < sort_object->size)
					break;
				else if (object->size == sort_object->size)
					sort_type = BSORT_NAME;
			}

			// Sort by type
			else if (type == BSORT_TYPE)
			{
				BOOL skip_name_compare = FALSE;

				// Primary key: match Workbench's "Sort By Type" so users
				// get the familiar DIRS / TOOLS / PROJECTS grouping
				// (issue #26 follow-up). The DiskObject->do_Type values
				// (WBDISK=1, WBDRAWER=2, WBTOOL=3, WBPROJECT=4,
				// WBGARBAGE=5, ...) sort numerically into exactly that
				// order. We only apply this key when BOTH sides have an
				// icon; if either is icon-less we fall through to the
				// previous filetype-name comparison so icon-less entries
				// don't get artificially placed ahead of every WB type.
				if (object->icon && sort_object->icon)
				{
					short t1 = object->icon->do_Type;
					short t2 = sort_object->icon->do_Type;

					if (t1 < t2)
						break;
					if (t1 > t2)
					{
						// object's category sorts after sort_object's;
						// the WB key has fully decided the order, so
						// skip the secondary name comparison too.
						skip_name_compare = TRUE;
					}
					// t1 == t2: fall through to filetype-name compare
				}

				// Same WB category, or icon-less on one/both sides:
				// keep the previous behaviour and order by filetype name.
				if (!skip_name_compare)
				{
					Cfg_Filetype *type1, *type2;
					short res;

					// Get filetypes
					type1 = backdrop_get_filetype(info, object);
					type2 = backdrop_get_filetype(info, sort_object);

					// Got filetypes?
					if (type1 && type2)
					{
						if ((res = stricmp(type1->type.name, type2->type.name)) < 0)
							break;
						else if (res == 0)
							sort_type = BSORT_NAME;
					}
					else
						sort_type = BSORT_NAME;
				}
			}

			// Sort by name?
			if (sort_type == BSORT_NAME)
			{
				char *name1, *name2;

				// Get name pointers
				name1 = (object->flags & BDOF_CUSTOM_LABEL) ? object->device_name : object->name;
				name2 = (sort_object->flags & BDOF_CUSTOM_LABEL) ? sort_object->device_name : sort_object->name;

				// Compare names
				if (stricmp(name1, name2) < 0)
					break;
			}

			// Sort by position
			else if (sort_type < BSORT_NAME && object->value < sort_object->value)
				break;

			// Remember previous
			before_object = sort_object;
		}

		// If we're aligning, we need to remove from main list
		if (align)
			Remove((struct Node *)object);

		// Valid position?
		if (sort_object->node.ln_Succ)
		{
			// Object to add after?
			if (before_object)
			{
				// Add before this object
				Insert(&temp, (struct Node *)object, (struct Node *)before_object);
			}

			// Add to head
			else
				AddHead(&temp, (struct Node *)object);
		}

		// Otherwise add to end
		else
			AddTail(&temp, (struct Node *)object);

		// Get next
		object = next;
	}

	// Unlock filetype lists if sorting by type
	if (type == BSORT_TYPE)
		unlock_listlock(&GUI->filetypes);

	// Aligning?
	if (align)
	{
		struct Node *node, *next;

		// Move from temp list into main list manually
		for (node = temp.lh_TailPred; node->ln_Pred; node = next)
		{
			// Cache next
			next = node->ln_Pred;

			// Add to main list
			AddHead(&info->objects.list, node);
		}
	}

	// Can copy pointers
	else
	{
		// Copy from temp list back into backdrop list
		info->objects.list = temp;
		info->objects.list.lh_Head->ln_Pred = (struct Node *)&info->objects.list.lh_Head;
		info->objects.list.lh_TailPred->ln_Succ = (struct Node *)&info->objects.list.lh_Tail;
	}
}

// Make sure that a given icon is visible
void backdrop_make_visible(BackdropInfo *info, BackdropObject *object)
{
	struct Rectangle rect;
	short scroll_x = 0, scroll_y = 0;

	// Non-backdrop window open?
	if (!info->window || info->window->Flags & WFLG_BACKDROP ||
		(info->lister && info->lister->more_flags & LISTERF_TITLEBARRED))
		return;

	// Build visible rectangle
	rect.MinX = info->offset_x;
	rect.MinY = info->offset_y;
	rect.MaxX = rect.MinX + RECTWIDTH(&info->size) - 1;
	rect.MaxY = rect.MinY + RECTHEIGHT(&info->size) - 1;

	// Icon off to the right?
	if (object->full_size.MaxX > rect.MaxX)
		scroll_x = (object->full_size.MaxX - rect.MaxX) + 8;

	// Or off to the left?
	else if (object->full_size.MinX < rect.MinX)
		scroll_x = (object->full_size.MinX - rect.MinX) - 8;

	// Icon off to the bottom?
	if (object->full_size.MaxY > rect.MaxY)
		scroll_y = (object->full_size.MaxY - rect.MaxY) + 8;

	// Or off to the top?
	else if (object->full_size.MinY < rect.MinY)
		scroll_y = (object->full_size.MinY - rect.MinY) - 8;

	// Need to scroll?
	if (scroll_x || scroll_y)
	{
		long oldpos;
		IPTR pos;
		short which;

		// Get old horizontal position
		GetAttr(PGA_Top, (Object *)info->horiz_scroller, &pos);
		oldpos = pos;

		// Add scroll factor
		oldpos += scroll_x;
		if (oldpos < 0)
			oldpos = 0;

		// Update gadget
		SetGadgetAttrs(info->horiz_scroller, info->window, 0, PGA_Top, oldpos, TAG_END);

		// Get old vertical position
		GetAttr(PGA_Top, (Object *)info->vert_scroller, &pos);
		oldpos = pos;

		// Add scroll factor
		oldpos += scroll_y;
		if (oldpos < 0)
			oldpos = 0;

		// Update gadget
		SetGadgetAttrs(info->vert_scroller, info->window, 0, PGA_Top, oldpos, TAG_END);

		// Sliders that need changing
		which = 0;
		if (scroll_x)
			which |= SLIDER_HORZ;
		if (scroll_y)
			which |= SLIDER_VERT;

		// Update display
		backdrop_pos_slider(info, which);
	}
}

// Get the size of an icon (including text)
void backdrop_icon_size(BackdropInfo *info, BackdropObject *object, short *width, short *height)
{
	struct TextExtent extent;
	char *name, namebuf[40];
	short w, border = 0;

	// Bad disk?
	if (object->type == BDO_BAD_DISK)
	{
		// Get bad disk name
		backdrop_bad_disk_name(object, namebuf);
		name = namebuf;
	}

	// Otherwise, get name pointer from icon
	else
		name = (object->flags & BDOF_CUSTOM_LABEL) ? object->device_name : object->name;

	// Get icon width
	w = object->pos.Width;
	if (backdrop_icon_border(object))
	{
		w += ICON_BORDER_X * 2;
		border = 1;
	}

	// Initialise extent
	extent.te_Height = 8;
	extent.te_Width = strlen(name) * 8;

	// Need to get text size?
	if (info->window && (width || height))
	{
		short max_width = 0;

		// Splitting long labels?
		if (environment->env->desktop_flags & DESKTOPF_SPLIT_LABELS)
		{
			// Calculate maximum text width (minimum 6 chars)
			max_width = w + (w >> 1);
			if (max_width < info->rp.Font->tf_XSize * 6)
				max_width = info->rp.Font->tf_XSize * 6;
		}

		// Get text pixel size
		TextMultiLine(&info->rp, name, -1, max_width, TMLF_CENTER | TMLF_EXTENT, &extent);
	}

	// Want height?
	if (height)
	{
		// Get icon height
		*height = object->pos.Height;
		if (border)
			*height += ICON_BORDER_Y_TOP + ICON_BORDER_Y_BOTTOM - 2;
		if (!(object->flags & BDOF_NO_LABEL))
			*height += extent.te_Height + ICON_LABEL_SPACE;
	}

	// Want width?
	if (width)
	{
		// Get icon width
		*width = w;

		// Icon label?
		if (!(object->flags & BDOF_NO_LABEL))
		{
			// See if text is bigger than image
			if (extent.te_Width > *width)
				*width = extent.te_Width;
		}
	}
}

// Get filetype for an object
Cfg_Filetype *backdrop_get_filetype(BackdropInfo *info, BackdropObject *object)
{
	Cfg_Filetype *filetype = 0;

	// Object has filetype set?
	if (object->filetype)
	{
		// Check filetype is still in list
		if (filetype_check(object->filetype))
		{
			// Use cached pointer
			return object->filetype;
		}
	}

	// Is backdrop attached to a lister?
	if (info->lister)
	{
		DirEntry *entry;

		// Look for entry in lister
		if ((entry = find_entry(&info->lister->cur_buffer->entry_list, object->name, 0, DWF_CASE)))
		{
			char *ptr;

			// Does entry have a description?
			if ((ptr = (char *)GetTagData(DE_Filetype, 0, entry->de_Tags)))
			{
				// Get filetype from list
				filetype = filetype_find(ptr, 0);
			}
		}
	}

	// Don't have a filetype yet?
	if (!filetype)
	{
		BPTR lock, old;

		// Get icon lock
		if ((lock = backdrop_icon_lock(object)))
		{
			// Change current directory
			old = CurrentDir(lock);

			// Match filetype
			filetype = filetype_identify(object->name, FTTYPE_ANY, 0, 0);

			// Restore directory, free lock
			UnLock(CurrentDir(old));
		}
	}

	// Save filetype pointer
	object->filetype = filetype;

	// Return filetype pointer
	return filetype;
}

// Get a 'fake' show rectangle
void backdrop_show_rect(BackdropInfo *info, BackdropObject *object, short x, short y)
{
	short width, height;

	// Get icon size
	backdrop_icon_size(info, object, &width, &height);

	// Fake show rectangle
	object->show_rect.MinX = x - ((width - object->pos.Width) >> 1);
	object->show_rect.MinY = y;
	object->show_rect.MaxX = object->show_rect.MinX + width - 1;
	object->show_rect.MaxY = object->show_rect.MinY + height - 1;
}

// Check grid coordinates
void backdrop_check_grid(long *x, long *y)
{
	// Hoist into locals - this gets called per icon in the lineup loop,
	// no point doing two pointer dereferences three times each.
	UWORD gx = environment->env->env_icon_grid_x;
	UWORD gy = environment->env->env_icon_grid_y;

	if (x && gx > 1 && *x > 0)
		*x = ((*x + gx - 1) / gx) * gx;
	if (y && gy > 1 && *y > 0)
		*y = ((*y + gy - 1) / gy) * gy;
}

// Line-up backdrop objects
void backdrop_lineup_objects(BackdropInfo *info)
{
	BackdropObject *object;

	// Lock backdrop list
	lock_listlock(&info->objects, 0);

	// Go through backdrop list
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		long x, y;

		// Check object isn't locked
		if (object->flags & BDOF_LOCKED)
			continue;

		// Get position
		x = object->pos.Left;
		y = object->pos.Top;

		// Check coordinates against grid
		backdrop_check_grid(&x, &y);

		// Shift position
		x -= environment->env->env_icon_grid_x - CLEANUP_START_X;
		y -= environment->env->env_icon_grid_y - CLEANUP_START_Y;

		// Store new position
		object->pos.Left = x;
		object->pos.Top = y;
	}

	// Unlock backdrop list
	unlock_listlock(&info->objects);

	// Show objects
	backdrop_show_objects(info, BDSF_CLEAR | BDSF_RECALC);
}

// Resize the backdrop's window so its content area fits the bounding box of
// every positioned (non-locked) icon. Used for the new "Resize to fit" menu
// item; meant to be paired with a CleanUp so the layout is tidy first.
// No-op for backdrop windows (the desktop spans the screen) and minimised
// (titlebarred) listers.
BOOL backdrop_resize_to_fit(BackdropInfo *info)
{
	BackdropObject *object;
	struct Window *window;
	struct Screen *screen;
	long min_x, min_y, max_x, max_y;
	long content_w, content_h;
	long border_w, border_h;
	long new_w, new_h;
	long min_w, min_h;
	long max_w, max_h;
	BOOL has_icon = FALSE;

	if (!info || !(window = info->window))
		return FALSE;

	// The desktop / backdrop window can't be resized (it's the screen).
	if (window->Flags & WFLG_BACKDROP)
		return FALSE;

	// Titlebar-minimised listers must be restored first.
	if (info->lister && (info->lister->more_flags & LISTERF_TITLEBARRED))
		return FALSE;

	screen = window->WScreen;

	// Initialise bbox to first icon's full_size (sentinels avoid limits.h)
	min_x = max_x = 0;
	min_y = max_y = 0;

	// Lock backdrop list while we walk it
	lock_listlock(&info->objects, FALSE);

	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		// Only count icons that have been placed - icons without a valid
		// position would skew the bbox towards 0/0.
		if (object->flags & BDOF_NO_POSITION)
			continue;
		if (!object->icon)
			continue;

		if (!has_icon)
		{
			min_x = object->full_size.MinX;
			min_y = object->full_size.MinY;
			max_x = object->full_size.MaxX;
			max_y = object->full_size.MaxY;
			has_icon = TRUE;
		}
		else
		{
			if (object->full_size.MinX < min_x)
				min_x = object->full_size.MinX;
			if (object->full_size.MinY < min_y)
				min_y = object->full_size.MinY;
			if (object->full_size.MaxX > max_x)
				max_x = object->full_size.MaxX;
			if (object->full_size.MaxY > max_y)
				max_y = object->full_size.MaxY;
		}
	}

	unlock_listlock(&info->objects);

	if (!has_icon)
		return FALSE;

	// Required content area: from the leftmost/topmost icon back to 0 (the
	// content origin) plus the bbox itself, plus a small visual margin so
	// the rightmost/bottommost icon doesn't kiss the border.
	if (min_x > 0)
		min_x = 0;	  // content always starts at 0 in window-local coords
	if (min_y > 0)
		min_y = 0;

	content_w = (max_x - min_x + 1) + CLEANUP_START_X;
	content_h = (max_y - min_y + 1) + CLEANUP_START_Y;

	// Convert content area to outer window dimensions
	border_w = window->BorderLeft + window->BorderRight + info->left_border + info->right_border;
	border_h = window->BorderTop + window->BorderBottom + info->top_border + info->bottom_border;

	new_w = content_w + border_w;
	new_h = content_h + border_h;

	// Clamp to screen edges - we don't want to push the window off-screen.
	if (screen)
	{
		max_w = screen->Width - window->LeftEdge;
		max_h = screen->Height - window->TopEdge;
		if (new_w > max_w)
			new_w = max_w;
		if (new_h > max_h)
			new_h = max_h;
	}

	// Clamp to the lister's recorded minimums where we know them; for
	// non-lister windows (groups) fall back to a sane floor.
	if (info->lister && info->lister->win_limits.Left > 0)
		min_w = info->lister->win_limits.Left;
	else
		min_w = 100;
	if (info->lister && info->lister->win_limits.Top > 0)
		min_h = info->lister->win_limits.Top;
	else
		min_h = 50;

	if (new_w < min_w)
		new_w = min_w;
	if (new_h < min_h)
		new_h = min_h;

	// If nothing actually changes, skip the OS round-trip.
	if (new_w == window->Width && new_h == window->Height)
		return FALSE;

	// Apply the new size; IDCMP_NEWSIZE will handle layout/refresh.
	ChangeWindowBox(window, window->LeftEdge, window->TopEdge, (long)new_w, (long)new_h);
	return TRUE;
}
