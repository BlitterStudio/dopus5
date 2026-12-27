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

#include <ctype.h>

#include "dopus.h"

// Keys typed closer together than this belong to one name
#define TYPE_SELECT_MS 1500

// The name shown under an icon
static char *backdrop_typed_name(BackdropObject *object)
{
	return (object->flags & BDOF_CUSTOM_LABEL) ? object->device_name : object->name;
}

// First icon by name that starts with the typed characters; with "after",
// the one that follows it, icons with the same name in list order
static BackdropObject *backdrop_find_typed(BackdropInfo *info, char *typed, BackdropObject *after)
{
	BackdropObject *object, *found = 0;
	short len = strlen(typed);
	BOOL passed = 0;

	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		if (object == after)
		{
			passed = 1;
			continue;
		}
		if (!object->icon || Strnicmp(backdrop_typed_name(object), typed, len) != 0)
			continue;
		if (after)
		{
			long order = Stricmp(backdrop_typed_name(object), backdrop_typed_name(after));

			if (order < 0 || (order == 0 && !passed))
				continue;
		}
		if (!found || Stricmp(backdrop_typed_name(object), backdrop_typed_name(found)) < 0)
			found = object;
	}

	return found;
}

// Is a function assigned to this key in the window the icons are in?
BOOL backdrop_typed_function(BackdropInfo *info, struct IntuiMessage *msg)
{
	// A held key is still that function's key
	UWORD qual = msg->Qualifier & ~IEQUALIFIER_REPEAT;

	if (info->lister)
		return match_function_key(
				   msg->Code, qual, 0, lister_dual_active_side(info->lister), WINDOW_LISTER, 0) != 0;

	if (info->flags & BDIF_MAIN_DESKTOP)
		return match_function_key(msg->Code, qual, 0, 0, WINDOW_BACKDROP, 0) != 0;

	// Program groups run no functions from keys
	return 0;
}

// Change the selection state of one icon, and redraw it if asked to
static void backdrop_type_state(BackdropInfo *info, BackdropObject *object, short state, BOOL redraw)
{
	if ((object->state ? 1 : 0) != state)
	{
		object->state = state;
		object->flags |= BDOF_STATE_CHANGE;
		if (redraw)
			backdrop_render_object(info, object, BRENDERF_CLIP);
	}
}

// Select an icon by typing the start of its name, as Workbench does.  With
// start clear the key may only continue a name that is being typed.
// Returns TRUE if the key was used.
BOOL backdrop_type_select(BackdropInfo *info, struct IntuiMessage *msg, BOOL start)
{
	BackdropObject *object, *match = 0, *current;
	char typed[sizeof(info->type_buffer)];
	char key = 0;
	short len = 0;
	BOOL step = 0;

	// Not a key of the main keyboard, or a command?
	if (!info || msg->Code > 0x41 || msg->Qualifier & (IEQUAL_ANYAMIGA | IEQUALIFIER_CONTROL))
		return 0;

	// A busy lister takes no names
	if (info->lister && info->lister->flags & (LISTERF_BUSY | LISTERF_LOCK))
		return 0;

	// Icons are being placed on the desktop?
	if (info->flags & BDIF_MAIN_DESKTOP && GUI->flags2 & GUIF2_ICONPOS)
		return 0;

	// A key assigned to a function keeps its function
	if (backdrop_typed_function(info, msg))
	{
		info->type_buffer[0] = 0;
		return 0;
	}

	// Still typing a name?
	if (info->type_buffer[0] && msg->Seconds - info->type_sec < 3 &&
		(long)(msg->Seconds - info->type_sec) * 1000 + ((long)msg->Micros - (long)info->type_mic) / 1000 <
			TYPE_SELECT_MS)
		len = strlen(info->type_buffer);

	// Too long ago: what was typed then is no part of this name
	else
		info->type_buffer[0] = 0;

	stccpy(typed, info->type_buffer, len + 1);

	// Backspace takes the last character back
	if (msg->Code == 0x41)
	{
		if (!len)
			return 0;
		typed[--len] = 0;
	}

	// Otherwise the key must give a printable character, and a letter or
	// digit to begin with
	else
	{
		UBYTE ch;

		ConvertRawKey(msg->Code, msg->Qualifier, &key);
		ch = (UBYTE)key;

		if (ch < ' ' || (ch > '~' && ch <= 0xa0))
			return 0;
		if (!len && (!start || (ch < 0x80 && !isalnum(ch))))
			return 0;

		if (len < (short)sizeof(typed) - 1)
		{
			typed[len] = key;
			typed[len + 1] = 0;
		}
	}

	info->type_sec = msg->Seconds;
	info->type_mic = msg->Micros;

	// Backed up to nothing
	if (!typed[0])
	{
		info->type_buffer[0] = 0;
		return 1;
	}

	lock_listlock(&info->objects, 1);

	current = find_backdrop_object(info, info->type_object);

	// The same first letter once more, straight away or after a pause, steps
	// on to the next icon that has it
	if (key && current && Strnicmp(backdrop_typed_name(current), typed, 1) == 0)
	{
		if (!len)
			step = current->state || info->flags & BDIF_KEY_SELECTION;
		else if (len == 1 && Strnicmp(&key, info->type_buffer, 1) == 0 &&
				 !backdrop_find_typed(info, typed, 0))
		{
			typed[1] = 0;
			step = 1;
		}
	}

	// Past the last one, or a name found afresh
	if (step)
		match = backdrop_find_typed(info, typed, current);
	if (!match)
		match = backdrop_find_typed(info, typed, 0);

	// Space or punctuation that continues no name is left to do what it does
	// at any other time
	if (!match && key && (UBYTE)key < 0x80 && !isalnum((UBYTE)key))
	{
		unlock_listlock(&info->objects);
		info->type_buffer[0] = 0;
		return 0;
	}

	// A letter that matches nothing is dropped
	if (match)
	{
		strcpy(info->type_buffer, typed);

		// In keyboard selection mode, move the cursor there
		if (info->flags & BDIF_KEY_SELECTION)
		{
			if ((object = find_backdrop_object(info, info->current_sel_object)) && object != match)
			{
				object->flags &= ~BDOF_SELECTED;
				backdrop_render_object(info, object, BRENDERF_CLIP);
			}
			backdrop_make_visible(info, match);
			match->flags |= BDOF_SELECTED;
			backdrop_render_object(info, match, BRENDERF_CLIP);
			info->current_sel_object = match;
		}

		// Otherwise make it the only selected icon
		else
		{
			short count = 0;

			// Count the others that are selected
			for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
				 object = (BackdropObject *)object->node.ln_Succ)
			{
				if (object != match && object->icon && object->state)
					++count;
			}

			// Deselect them, redrawing each only if they are few
			for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
				 object = (BackdropObject *)object->node.ln_Succ)
			{
				if (object != match && object->icon)
					backdrop_type_state(info, object, 0, count < 4);
			}

			// Forget a tool that was selected before, or Return would open that; remember this one if it is a tool
			if (match->type != BDO_APP_ICON && match->icon->do_Type == WBTOOL)
				info->first_sel_tool = match;
			else
				info->first_sel_tool = 0;

			backdrop_make_visible(info, match);
			backdrop_type_state(info, match, 1, count < 4);

			// Need to redraw them all?
			if (count >= 4)
				backdrop_show_objects(info, 0);
		}

		info->type_object = match;
	}

	unlock_listlock(&info->objects);

	if (match)
	{
		// Functions act on the source, so make this lister the source as a click does
		if (info->lister && !(info->flags & BDIF_KEY_SELECTION) &&
			!(info->lister->flags & (LISTERF_SOURCE | LISTERF_SOURCEDEST_LOCK)))
			lister_do_function(info->lister, MENU_LISTER_SOURCE);

		backdrop_fix_count(info, 1);
		if (info->lister)
			lister_fix_menus(info->lister, 1);
	}

	return 1;
}

// Select all objects
void backdrop_select_all(BackdropInfo *info, short state)
{
	BackdropObject *object;
	BOOL draw = 0;

	// Lock backdrop list
	lock_listlock(&info->objects, 0);

	// Go through backdrop list
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		// Is object not selected?
		if (((state && !object->state) || (!state && object->state)) && object->icon)
		{
			// Select object
			object->state = state;
			object->flags |= BDOF_STATE_CHANGE;

			/*
						// Add to selection list
						backdrop_selection_list(info,object);
			*/
			draw = 1;
		}
	}

	// Unlock backdrop list
	unlock_listlock(&info->objects);

	// Fix selection count
	backdrop_fix_count(info, 1);

	// Fix menus for a lister
	if (info->lister)
		lister_fix_menus(info->lister, 1);

	// Show objects
	if (draw)
		backdrop_show_objects(info, 0);
}

// Select all objects within an area
void backdrop_select_area(BackdropInfo *info, short state)
{
	BackdropObject *object;

	// Dragging?
	if (GUI->flags2 & GUIF2_ICONPOS && info->flags & BDIF_MAIN_DESKTOP)
		return;

	// Lock backdrop list
	lock_listlock(&info->objects, 0);

	// Install clip
	if (info->clip_region)
		InstallClipRegion(info->window->WLayer, info->clip_region);

	// Go through backdrop list
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		// Valid icon?
		if (object->icon)
		{
			// Icon temporarily selected?
			if (object->state == 2)
			{
				// Turn it on?
				if (state == 1)
				{
					// Select object
					object->state = 1;

					// Is this a tool?
					if (object->type != BDO_APP_ICON && object->icon->do_Type == WBTOOL)
					{
						// If no tools selected, remember this one
						if (!info->first_sel_tool)
							info->first_sel_tool = object;
					}
				}

				// See if it needs to be turned off
				else if (state == 0 || !(geo_box_intersect(&object->image_rect, &info->select)))
				{
					// Deselect this object
					object->state = 0;
					object->flags |= BDOF_STATE_CHANGE;
					backdrop_render_object(info, object, 0);
				}
			}

			// Currently off?
			else if (!object->state && state == 2)
			{
				// See if icon is in select area
				if (geo_box_intersect(&object->image_rect, &info->select))
				{
					// Select this object
					object->state = 2;
					object->flags |= BDOF_STATE_CHANGE;
					backdrop_render_object(info, object, 0);
				}
			}
		}
	}

	// Fix selection count
	backdrop_fix_count(info, 1);

	// Remove clip
	if (info->clip_region)
		InstallClipRegion(info->window->WLayer, 0);

	// Unlock backdrop list
	unlock_listlock(&info->objects);
}
