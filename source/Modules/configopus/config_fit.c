#include "config_lib.h"
#include "config_fit.h"

// A listview keeps this much of its width for its border and scroller (listview_get_dims)
#define FIT_LIST_CHROME 24

// Space between a gadget and the label to its right (button_class.c)
#define FIT_RIGHT_GAP 7
// Space before a label placed to the left of a gadget (button_class.c)
#define FIT_LEFT_GAP 8
// GadTools draws an entry field 4 pixels inside its box, and its label ends 3 pixels before the box
#define FIT_FIELD_GAP 7
// Least space between a button's text and its border
#define FIT_BUTTON_PAD 6
// Space a cycle gadget keeps for its arrows
#define FIT_CYCLE_ARROWS 20
// A label may come this close to the frame or the gadget next to it
#define FIT_SLACK 2

// Scales are 16.16 fixed point
#define FIT_ONE (1 << 16)
#define FIT_STEP (FIT_ONE >> 4)
#define FIT_PASSES 8

// Where a piece of text has to fit
#define FIT_CHECK_IN 0	   // inside its own gadget
#define FIT_CHECK_RIGHT 1  // from the right edge of its gadget
#define FIT_CHECK_ABOVE 2  // from the left edge of its gadget
#define FIT_CHECK_TEXT 3   // from the left edge of its own box
#define FIT_CHECK_LEFT 4   // up to the left edge of its gadget

// A position or size in characters, as opposed to a proportion or a special value
#define fit_is_chars(v) ((v) >= 0 && (v) < POS_PROPORTION)

typedef struct
{
	const ObjectDef *source;  // the layout as it was written
	ObjectDef *objects;		  // the layout with the new dimensions, 0 while it is the original
	GL_Object *layout;		  // where the objects end up
	short *extra, *shift;	  // width added to an object, distance it was moved right
	short count;			  // objects before OD_END
} FitList;

typedef struct
{
	UWORD id;	  // the listview
	short width;  // its widest entry
} FitText;

typedef struct
{
	short list, index;	// the object the text belongs to
	short kind, gap;	// where the text starts
	short oindex;		// the object in its way, -1 for the edge of the area
	short need;			// width of the text
	short room;			// room it has at the scale measured from
} FitCheck;

struct _ConfigFit
{
	struct Screen *default_screen;
	long max_width;
	struct TextFont *font;
	short xsize, ysize;
	ConfigWindow dims;
	ULONG scale;
	struct Window window;	// stands in for the real window while measuring
	struct RastPort rport;	// carries the font, to measure text
	FitList *lists;
	short list_count, list_space;
	FitText *texts;
	short text_count, text_space;
};

// Width of a text, without the underscore that marks a keyboard shortcut
static short fit_text_width(ConfigFit *fit, const char *text)
{
	short width = 0;

	for (; text && *text; text++)
	{
		if (*text != '_')
			width += TextLength(&fit->rport, text, 1);
	}
	return width;
}

// The text of an object
static const char *fit_text(const ObjectDef *obj)
{
	if (!obj->gadget_text)
		return 0;
	if (obj->flags & TEXTFLAG_TEXT_STRING)
		return (const char *)obj->gadget_text;
	return GetString(locale, obj->gadget_text);
}

// The widest value a cycle gadget can show
static short fit_cycle_width(ConfigFit *fit, const ObjectDef *obj)
{
	struct TagItem *tag;
	const UWORD *id;
	short width, best = 0;

	if ((tag = FindTagItem(GTCustom_LocaleLabels, obj->taglist)))
	{
		for (id = (const UWORD *)tag->ti_Data; id[0]; id++)
		{
			if ((width = fit_text_width(fit, GetString(locale, id[0]))) > best)
				best = width;
		}
	}
	return best;
}

// Pixels at a scale
static short fit_scaled(ULONG scale, short pixels)
{
	return (short)(((ULONG)pixels * scale + FIT_ONE / 2) >> 16);
}

// An object's dimensions at a scale: the characters grow, the pixels take up the rounding
static void fit_dims(ConfigFit *fit, FitList *list, short index, ULONG scale, struct IBox dims[2])
{
	const ObjectDef *obj = &list->source[index];
	short x = fit->xsize, pixels;

	dims[0] = obj->char_dims;
	dims[1] = obj->fine_dims;

	if (fit_is_chars(dims[0].Width))
	{
		pixels = fit_scaled(scale, dims[0].Width * x);
		dims[0].Width = pixels / x;
		dims[1].Width += pixels % x;
	}
	else if (dims[0].Width < SIZE_MAX_LESS)
	{
		pixels = fit_scaled(scale, (SIZE_MAX_LESS - dims[0].Width) * x);
		dims[0].Width = SIZE_MAX_LESS - pixels / x;
		dims[1].Width -= pixels % x;
	}
	dims[1].Width += list->extra[index];

	if (dims[0].Left >= 0 && (dims[0].Left & POS_REL_RIGHT))
	{
		pixels = fit_scaled(scale, (dims[0].Left & ~POS_REL_RIGHT) * x);
		dims[0].Left = POS_REL_RIGHT | (pixels / x);
		dims[1].Left += pixels % x;
	}
	else if (fit_is_chars(dims[0].Left))
	{
		pixels = fit_scaled(scale, dims[0].Left * x);
		dims[0].Left = pixels / x;
		dims[1].Left += pixels % x;
	}
	else if (dims[0].Left < POS_RIGHT_JUSTIFY)
	{
		pixels = fit_scaled(scale, (POS_RIGHT_JUSTIFY - dims[0].Left) * x);
		dims[0].Left = POS_RIGHT_JUSTIFY - pixels / x;
		dims[1].Left -= pixels % x;
	}
	dims[1].Left += list->shift[index];
}

// The area an object is laid out in
static void fit_inner(ConfigFit *fit, GL_Object *obj, struct IBox *inner)
{
	GL_Object *parent = (GL_Object *)obj->data_ptr;

	if (parent)
	{
		inner->Left = parent->dims.Left + 2;
		inner->Width = parent->dims.Width - 4;
	}
	else
	{
		inner->Left = 0;
		inner->Width = fit->window.Width;
	}
}

// The object with an ID, in the list being laid out first and then in the lists added before it
static GL_Object *fit_find(ConfigFit *fit, short list, UWORD id)
{
	short a, i;

	for (a = list; a >= 0; a--)
	{
		for (i = 0; i < fit->lists[a].count; i++)
		{
			if (fit->lists[a].layout[i].type != OD_SKIP && fit->lists[a].layout[i].id == id)
				return &fit->lists[a].layout[i];
		}
	}
	return 0;
}

// Work out where every object ends up at a scale, the way AddObjectList() places them
static void fit_layout(ConfigFit *fit, ULONG scale)
{
	short a, i, last;

	fit->window.Width = fit_scaled(scale, fit->dims.char_dim.Width * fit->xsize) + fit->dims.fine_dim.Width;
	fit->window.Height = fit->dims.char_dim.Height * fit->ysize + fit->dims.fine_dim.Height;

	for (a = 0; a < fit->list_count; a++)
	{
		FitList *list = &fit->lists[a];

		for (i = 0, last = -1; i < list->count; i++)
		{
			const ObjectDef *obj = &list->source[i];
			GL_Object *this = &list->layout[i], *parent = 0;
			struct TagItem *tag;
			struct IBox dims[2];
			struct NewGadget gadget;
			ULONG flags = 0;

			this->type = obj->type;
			if (obj->type == OD_SKIP)
				continue;

			this->id = obj->gadgetid;
			this->flags = obj->flags;
			this->text = (char *)fit_text(obj);

			// Relative to another object?
			if ((tag = FindTagItem(GTCustom_LayoutPos, obj->taglist)) ||
				(tag = FindTagItem(GTCustom_LayoutRel, obj->taglist)))
			{
				if ((parent = fit_find(fit, a, tag->ti_Data)) && tag->ti_Tag == GTCustom_LayoutRel)
					flags = WINDOW_OBJECT_PARENT;
			}

			fit_dims(fit, list, i, scale, dims);
			memset(&gadget, 0, sizeof(gadget));
			CalcObjectDims(&fit->window,
						   fit->font,
						   dims,
						   (struct IBox *)&gadget,
						   (last < 0) ? 0 : &list->layout[last],
						   flags,
						   this,
						   parent);
			this->dims.Left = gadget.ng_LeftEdge;
			this->dims.Top = gadget.ng_TopEdge;
			this->dims.Width = gadget.ng_Width;
			this->dims.Height = gadget.ng_Height;
			this->data_ptr = (IPTR)parent;

			last = i;
		}
	}
}

// Does an object take in another one entirely, like the frame around a group?
static BOOL fit_surrounds(GL_Object *outer, GL_Object *inner)
{
	return (outer->dims.Left <= inner->dims.Left && outer->dims.Top <= inner->dims.Top &&
			outer->dims.Left + outer->dims.Width >= inner->dims.Left + inner->dims.Width &&
			outer->dims.Top + outer->dims.Height >= inner->dims.Top + inner->dims.Height &&
			(outer->dims.Width > inner->dims.Width || outer->dims.Height > inner->dims.Height));
}

// Do the rows of an object overlap a range?
static BOOL fit_shares_rows(GL_Object *obj, short top, short bottom)
{
	return (obj->dims.Top < bottom && obj->dims.Top + obj->dims.Height > top);
}

// The nearest object of a list that starts at or right of a position and shares rows with a label
static short fit_obstacle_right(FitList *list, short index, short x, short top, short bottom)
{
	short i, best = -1;

	for (i = 0; i < list->count; i++)
	{
		GL_Object *obj = &list->layout[i];

		if (i == index || obj->type == OD_SKIP || obj->dims.Left < x)
			continue;
		if (!fit_shares_rows(obj, top, bottom) || fit_surrounds(obj, &list->layout[index]))
			continue;
		if (best < 0 || obj->dims.Left < list->layout[best].dims.Left)
			best = i;
	}
	return best;
}

// The nearest object of a list that ends at or left of a position and shares rows with a label
static short fit_obstacle_left(FitList *list, short index, short x, short top, short bottom)
{
	short i, right, best = -1;

	for (i = 0; i < list->count; i++)
	{
		GL_Object *obj = &list->layout[i];

		right = obj->dims.Left + obj->dims.Width;
		if (i == index || obj->type == OD_SKIP || right > x)
			continue;
		if (!fit_shares_rows(obj, top, bottom) || fit_surrounds(obj, &list->layout[index]))
			continue;
		if (best < 0 || right > list->layout[best].dims.Left + list->layout[best].dims.Width)
			best = i;
	}
	return best;
}

// The rows a label takes up
static void fit_rows(ConfigFit *fit, GL_Object *obj, short kind, short *top, short *bottom)
{
	if (kind == FIT_CHECK_ABOVE)
	{
		*bottom = obj->dims.Top - 2;
		*top = *bottom - fit->ysize;
	}
	else
	{
		*top = obj->dims.Top + ((obj->dims.Height - fit->ysize) >> 1);
		*bottom = *top + fit->ysize;
	}
}

// Where a gadget shows its label when the layout doesn't say (button_class.c, GadTools)
static ULONG fit_default_place(UWORD kind)
{
	switch (kind)
	{
	case CHECKBOX_KIND:
		return PLACETEXT_RIGHT;
	case STRING_KIND:
	case INTEGER_KIND:
	case SLIDER_KIND:
	case HOTKEY_KIND:
		return PLACETEXT_LEFT;
	case MY_LISTVIEW_KIND:
		return PLACETEXT_ABOVE;
	case BUTTON_KIND:
		return PLACETEXT_IN;
	}
	return 0;
}

// Space a gadget keeps before a label placed to its left
static short fit_gap(UWORD kind)
{
	return (kind == STRING_KIND || kind == INTEGER_KIND || kind == HOTKEY_KIND) ? FIT_FIELD_GAP : FIT_LEFT_GAP;
}

// The room a piece of text has in the layout as it stands
static short fit_room(ConfigFit *fit, FitCheck *check)
{
	FitList *list = &fit->lists[check->list];
	GL_Object *obj = &list->layout[check->index];
	struct IBox inner;
	short edge;

	if (check->kind == FIT_CHECK_IN)
		return obj->dims.Width - FIT_BUTTON_PAD;

	fit_inner(fit, obj, &inner);
	if (check->kind == FIT_CHECK_LEFT)
	{
		edge = (check->oindex >= 0) ? list->layout[check->oindex].dims.Left + list->layout[check->oindex].dims.Width
									: inner.Left;
		return obj->dims.Left - check->gap - edge;
	}

	edge = (check->oindex >= 0) ? list->layout[check->oindex].dims.Left : inner.Left + inner.Width;
	if (check->kind == FIT_CHECK_RIGHT)
		return edge - (obj->dims.Left + obj->dims.Width + check->gap);
	return edge - obj->dims.Left;
}

// Look at the labels from one scale and return the largest scale any of them needs
static ULONG fit_measure(ConfigFit *fit, ULONG from, ULONG to, FitCheck *checks)
{
	FitCheck *check;
	GL_Object *obj;
	const ObjectDef *source;
	const char *text;
	ULONG place, scale = from, wanted;
	short a, i, count = 0, top = 0, bottom = 0, need, room, x;

	fit_layout(fit, from);

	for (a = 0; a < fit->list_count; a++)
	{
		FitList *list = &fit->lists[a];

		for (i = 0; i < list->count; i++)
		{
			source = &list->source[i];
			obj = &list->layout[i];
			check = &checks[count];
			need = 0;

			// Text in a box of its own: left-justified text has to stop before what follows it
			if (source->type == OD_TEXT)
			{
				if ((text = fit_text(source)) && !(source->flags & (TEXTFLAG_RIGHT_JUSTIFY | TEXTFLAG_CENTER)))
				{
					check->kind = FIT_CHECK_TEXT;
					check->gap = 0;
					need = fit_text_width(fit, text);
					top = obj->dims.Top;
					bottom = top + fit->ysize;
				}
			}

			else if (source->type == OD_GADGET)
			{
				place = source->flags & (PLACETEXT_LEFT | PLACETEXT_RIGHT | PLACETEXT_ABOVE | PLACETEXT_IN);
				if (!place)
					place = fit_default_place(source->object_kind);

				switch (place)
				{
				// A button shows its text inside, a cycle shows one of its values there
				case PLACETEXT_IN:
					if (source->object_kind == BUTTON_KIND)
					{
						if ((text = fit_text(source)))
							need = fit_text_width(fit, text);
					}
					else if ((source->object_kind == CYCLE_KIND) && (need = fit_cycle_width(fit, source)))
						need += FIT_CYCLE_ARROWS;
					if (need)
						check->kind = FIT_CHECK_IN;
					check->gap = 0;
					break;

				case PLACETEXT_RIGHT:
				case PLACETEXT_ABOVE:
					if ((text = fit_text(source)))
					{
						check->kind = (place == PLACETEXT_RIGHT) ? FIT_CHECK_RIGHT : FIT_CHECK_ABOVE;
						check->gap = (place == PLACETEXT_RIGHT) ? FIT_RIGHT_GAP : 0;
						need = fit_text_width(fit, text);
						fit_rows(fit, obj, check->kind, &top, &bottom);
					}
					break;

				case PLACETEXT_LEFT:
					if ((text = fit_text(source)))
					{
						check->kind = FIT_CHECK_LEFT;
						check->gap = fit_gap(source->object_kind);
						need = fit_text_width(fit, text);
						fit_rows(fit, obj, check->kind, &top, &bottom);
					}
					break;
				}
			}

			if (!need)
				continue;

			check->list = a;
			check->index = i;
			check->need = need;
			check->oindex = -1;

			// What does the text run into?
			if (check->kind == FIT_CHECK_LEFT)
				check->oindex = fit_obstacle_left(list, i, obj->dims.Left - check->gap, top, bottom);
			else if (check->kind != FIT_CHECK_IN)
			{
				x = (check->kind == FIT_CHECK_RIGHT) ? obj->dims.Left + obj->dims.Width + check->gap : obj->dims.Left;
				check->oindex = fit_obstacle_right(list, i, x, top, bottom);
			}

			if ((check->room = fit_room(fit, check)) + FIT_SLACK < need)
				count++;
		}
	}

	// The room grows with the scale, most of it in step with it; see how much
	fit_layout(fit, to);
	for (i = 0; i < count; i++)
	{
		check = &checks[i];
		if ((room = fit_room(fit, check)) <= check->room)
			continue;
		wanted = from + (LONG)(to - from) * (check->need - FIT_SLACK - check->room) / (room - check->room);
		if (wanted > scale)
			scale = wanted;
	}

	return scale;
}

// Widen a listview as space allows, moving what lies to its right.
static void fit_widen(ConfigFit *fit, FitText *text)
{
	FitList *list = 0;
	GL_Object *obj = 0;
	const ObjectDef *other;
	short a, i, j, right, extra;
	long available = fit->max_width - config_fit_width(fit);

	if (available <= 0)
		return;
	fit_layout(fit, FIT_ONE);
	for (a = 0; a < fit->list_count && !obj; a++)
	{
		for (i = 0; i < fit->lists[a].count; i++)
		{
			if (fit->lists[a].layout[i].type != OD_SKIP && fit->lists[a].layout[i].id == text->id)
			{
				list = &fit->lists[a];
				obj = &list->layout[i];
				break;
			}
		}
	}
	if (!obj)
		return;

	extra = text->width + FIT_LIST_CHROME + 1 - obj->dims.Width;
	if (extra > available)
		extra = available;
	if (extra <= 0)
		return;

	list->extra[i] += extra;
	fit->dims.fine_dim.Width += extra;

	right = obj->dims.Left + obj->dims.Width;
	for (j = 0; j < list->count; j++)
	{
		other = &list->source[j];
		if (j == i || other->type == OD_SKIP || (other->char_dims.Left & POS_REL_RIGHT) ||
			!fit_is_chars(other->char_dims.Left))
			continue;
		if (list->layout[j].dims.Left < right ||
			!fit_shares_rows(&list->layout[j], obj->dims.Top, obj->dims.Top + obj->dims.Height))
			continue;
		list->shift[j] += extra;
	}
}

// Match CalcWindowDims' text overscan limit, leaving room for the window borders.
static long fit_screen_width(struct Screen *screen)
{
	struct Rectangle rect;
	long width = screen->Width;

	if (QueryOverscan(GetVPModeID(&screen->ViewPort), &rect, OSCAN_TEXT))
	{
		long overscan = rect.MaxX - rect.MinX + 1;
		if (overscan < width)
			width = overscan;
	}
	return width - screen->WBorLeft - screen->WBorRight - 8;
}

// The largest scale at which the window still fits on the screen.
static ULONG fit_limit(ConfigFit *fit)
{
	long width = fit->max_width;
	long chars = (long)fit->dims.char_dim.Width * fit->xsize;
	ULONG limit;

	if (!chars || width <= fit->dims.fine_dim.Width)
		return FIT_ONE;
	limit = (ULONG)((width - fit->dims.fine_dim.Width) << 16) / chars;
	return (limit > FIT_ONE) ? limit : FIT_ONE;
}

//
// Open a fit for a window laid out with 'dims' on 'screen'
//
ConfigFit *config_fit_new(struct Screen *screen, const ConfigWindow *dims)
{
	ConfigFit *fit;

	if (!(fit = AllocVec(sizeof(ConfigFit), MEMF_CLEAR)))
		return 0;

	if (!screen)
	{
		if (!(screen = LockPubScreen(0)))
		{
			FreeVec(fit);
			return 0;
		}
		fit->default_screen = screen;
	}
	fit->max_width = fit_screen_width(screen);
	fit->font = screen->RastPort.Font;
	fit->xsize = fit->font->tf_XSize;
	fit->ysize = fit->font->tf_YSize;
	fit->dims = *dims;
	fit->scale = FIT_ONE;
	InitRastPort(&fit->rport);
	SetFont(&fit->rport, fit->font);
	return fit;
}

void config_fit_free(ConfigFit *fit)
{
	short a;

	if (fit)
	{
		for (a = 0; a < fit->list_count; a++)
		{
			FreeVec(fit->lists[a].objects);
			FreeVec(fit->lists[a].layout);
		}
		FreeVec(fit->lists);
		FreeVec(fit->texts);
		if (fit->default_screen)
			UnlockPubScreen(0, fit->default_screen);
		FreeVec(fit);
	}
}

//
// A layout that will be added to the window
//
BOOL config_fit_add_list(ConfigFit *fit, const ObjectDef *objects)
{
	FitList *list, *lists;
	short count = 0;

	if (!fit || !objects)
		return 0;
	while (objects[count].type != OD_END)
		count++;

	if (fit->list_count == fit->list_space)
	{
		if (!(lists = AllocVec((fit->list_space + 8) * sizeof(FitList), MEMF_CLEAR)))
			return 0;
		if (fit->lists)
		{
			CopyMem(fit->lists, lists, fit->list_count * sizeof(FitList));
			FreeVec(fit->lists);
		}
		fit->lists = lists;
		fit->list_space += 8;
	}

	list = &fit->lists[fit->list_count];
	list->source = objects;
	list->count = count;
	if (!(list->layout = AllocVec(count * (sizeof(GL_Object) + 2 * sizeof(short)), MEMF_CLEAR)))
		return 0;
	list->extra = (short *)(list->layout + count);
	list->shift = list->extra + count;
	fit->list_count++;
	return 1;
}

//
// An entry of a listview in the window
//
void config_fit_add_text(ConfigFit *fit, UWORD gadgetid, const char *text)
{
	FitText *texts;

	if (!fit || !text)
		return;

	if (fit->text_count == fit->text_space)
	{
		if (!(texts = AllocVec((fit->text_space + 8) * sizeof(FitText), MEMF_CLEAR)))
			return;
		if (fit->texts)
		{
			CopyMem(fit->texts, texts, fit->text_count * sizeof(FitText));
			FreeVec(fit->texts);
		}
		fit->texts = texts;
		fit->text_space += 8;
	}

	fit->texts[fit->text_count].id = gadgetid;
	fit->texts[fit->text_count].width = fit_text_width(fit, text);
	fit->text_count++;
}

//
// Work out the scale and build the layouts
//
void config_fit_calculate(ConfigFit *fit)
{
	FitCheck *checks;
	FitList *list;
	struct IBox dims[2];
	ULONG scale, limit;
	short a, i, pass, total = 0, changed, pixels;

	if (!fit || !fit->list_count)
		return;

	// List entries get the available space before stretching the rest of the layout.
	for (a = 0; a < fit->text_count; a++)
		fit_widen(fit, &fit->texts[a]);

	// Stretch the layouts until the labels fit or the screen width is reached.
	scale = FIT_ONE;
	limit = fit_limit(fit);
	for (a = 0; a < fit->list_count; a++)
		total += fit->lists[a].count;
	if (limit > FIT_ONE && (checks = AllocVec(total * sizeof(FitCheck), 0)))
	{
		for (pass = 0; pass < FIT_PASSES && scale < limit; pass++)
		{
			ULONG wanted = fit_measure(fit, scale, scale + FIT_STEP, checks);

			if (wanted <= scale + (FIT_ONE >> 8))
				break;
			scale = (wanted < limit) ? wanted : limit;
		}
		FreeVec(checks);
	}
	fit->scale = scale;
	if (fit->default_screen)
	{
		UnlockPubScreen(0, fit->default_screen);
		fit->default_screen = 0;
	}

	// The window grows with its layouts
	pixels = fit_scaled(scale, fit->dims.char_dim.Width * fit->xsize);
	fit->dims.char_dim.Width = pixels / fit->xsize;
	fit->dims.fine_dim.Width += pixels % fit->xsize;

	for (a = 0; a < fit->list_count; a++)
	{
		list = &fit->lists[a];

		// Anything to change?
		for (i = 0, changed = (scale != FIT_ONE); i < list->count && !changed; i++)
			changed = (list->extra[i] || list->shift[i]);
		if (!changed)
			continue;

		// Out of memory: the window gets the layout as it was written
		if (!(list->objects = AllocVec((list->count + 1) * sizeof(ObjectDef), 0)))
			continue;
		for (i = 0; i <= list->count; i++)
		{
			list->objects[i] = list->source[i];
			if (i < list->count)
			{
				fit_dims(fit, list, i, scale, dims);
				list->objects[i].char_dims = dims[0];
				list->objects[i].fine_dims = dims[1];
			}
		}
	}
}

//
// The window's dimensions
//
const ConfigWindow *config_fit_window(ConfigFit *fit)
{
	return &fit->dims;
}

//
// The width the window has inside its border, with room for the labels
//
short config_fit_width(ConfigFit *fit)
{
	return (fit) ? fit->dims.char_dim.Width * fit->xsize + fit->dims.fine_dim.Width : 0;
}

//
// Dimensions with the fit's scale applied, for the smallest size the window may have
//
void config_fit_scale(ConfigFit *fit, ConfigWindow *dims)
{
	if (fit)
	{
		short pixels = fit_scaled(fit->scale, dims->char_dim.Width * fit->xsize);

		dims->char_dim.Width = pixels / fit->xsize;
		dims->fine_dim.Width += pixels % fit->xsize;
	}
}

//
// The layout to add to the window in place of 'objects'
//
const ObjectDef *config_fit_objects(ConfigFit *fit, const ObjectDef *objects)
{
	short a;

	if (fit)
	{
		for (a = 0; a < fit->list_count; a++)
		{
			if (fit->lists[a].source == objects)
				return (fit->lists[a].objects) ? fit->lists[a].objects : fit->lists[a].source;
		}
	}
	return objects;
}
