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

// Set the position of an icon, -1 for none
static void snapshot_set_position(struct DiskObject *icon, BOOL unsnapshot, short x, short y)
{
	// Using Workbench positions?
	if (environment->env->display_options & DISPOPTF_ICON_POS)
	{
		// Set position
		icon->do_CurrentX = (unsnapshot) ? NO_ICON_POSITION : x - WBICONMAGIC_X;
		icon->do_CurrentY = (unsnapshot) ? NO_ICON_POSITION : y - WBICONMAGIC_Y;

		// Removing Opus positions?
		if (environment->env->display_options & DISPOPTF_REMOPUSPOS)
		{
			// Remove Opus position from icon
			SetIconFlags(icon, GetIconFlags(icon) & ~ICONF_POSITION_OK);
		}
	}

	// Using Opus positions
	else
	{
		// Set "position ok" flag
		SetIconFlags(icon, GetIconFlags(icon) | ICONF_POSITION_OK);

		// Update icon position
		SetIconPosition(icon, x, y);
	}
}

typedef struct
{
	LONG x, y;
	short opus_x, opus_y;
	ULONG flags;
} IconPlace;

static void snapshot_get_place(struct DiskObject *icon, IconPlace *place)
{
	place->x = icon->do_CurrentX;
	place->y = icon->do_CurrentY;
	GetIconPosition(icon, &place->opus_x, &place->opus_y);
	place->flags = GetIconFlags(icon);
}

// Save the new place of a dragged icon, if it has one on disk that is somewhere else.
// The icon is read again: the one in memory can be older than the file, or be an image
// that DOpus made for it
static BOOL snapshot_write_place(BackdropObject *object, short x, short y)
{
	char *name = (object->icon->do_Type == WBDISK) ? "Disk" : object->name;
	struct DiskObject *disk;
	IconPlace before, after;
	BOOL written = 0;
	BPTR lock, old;
	D_S(struct InfoData, data)

	if (!(lock = backdrop_icon_lock(object)))
		return 0;
	old = CurrentDir(lock);

	if (Info(lock, data) && data->id_DiskState != ID_WRITE_PROTECTED && (disk = GetDiskObject(name)))
	{
		snapshot_get_place(disk, &before);
		snapshot_set_position(disk, FALSE, x, y);
		snapshot_get_place(disk, &after);
		if (before.x != after.x || before.y != after.y || before.opus_x != after.opus_x ||
			before.opus_y != after.opus_y || before.flags != after.flags)
			written = WriteIcon(name, disk);
		FreeDiskObject(disk);
	}

	CurrentDir(old);
	UnLock(lock);
	return written;
}

// The icon file has been written, reload it in its lister
static void snapshot_reload(BackdropInfo *info, BackdropObject *object)
{
	char name[256];

	if (!info->lister)
		return;

	// In quotes, as it can have spaces
	snprintf(name, sizeof(name), "\"%s.info\"", (object->icon->do_Type == WBDISK) ? "Disk" : object->name);
	rexx_lister_reload_file(info->lister, name);
}

// Snapshot objects
static void snapshot_objects(BackdropInfo *info, BOOL unsnapshot, BOOL all, BackdropObject *icon, BOOL automatic)
{
	BackdropObject *object;
	Lister *lister;
	IPCData *ipc;
	BPTR old, lock;
	short count = 0, beep = 0;
	BOOL written;
#ifdef DISTINCT_OK
	BOOL save_env = 0;
#endif
	BOOL savepos = 0;

	// Lock backdrop list
	lock_listlock(&info->objects, 0);

	// Lock lister list
	lock_listlock(&GUI->lister_list, 0);

	// Lock group list
	lock_listlock(&GUI->group_list, 0);

	// Go through backdrop list
	for (object = (BackdropObject *)info->objects.list.lh_Head; object->node.ln_Succ;
		 object = (BackdropObject *)object->node.ln_Succ)
	{
		BOOL ok = 0;

		// Icon supplied?
		if (icon)
		{
			// Does it match?
			if (object != icon || !object->icon)
				continue;
		}

		// Is object selected?
		else if ((!object->state && !all) || !object->icon)
			continue;

		// Saving automatically, only what the drag moved
		if (automatic && object->flags & BDOF_LOCKED)
			continue;
		beep = !automatic;
		written = 1;

		// Appicon?
		if (object->type == BDO_APP_ICON)
		{
			// Does icon support snapshot itself?
			if (WB_AppIconFlags((struct AppIcon *)object->misc_data) & APPENTF_SNAPSHOT)
			{
				backdrop_appicon_message(object, (unsnapshot) ? BAPPF_UNSNAPSHOT : 0);
				++count;
			}

			// Otherwise, fake snapshot
			else if (*object->name)
				ok = 1;
		}

		// Otherwise, is it ok to snapshot?
		else if (object->type != BDO_BAD_DISK)
			ok = 1;

		// Ok to snapshot?
		if (ok)
		{
			short x, y;

			// UnShapshot?
			if (unsnapshot)
			{
				// Set "no position" position
				x = -1;
				y = -1;
			}

			// Snapshot
			else
			{
				// Drawer? A drag only moves its icon
				if (object->icon->do_DrawerData && !automatic)
				{
					// Group icon?
					if (object->type == BDO_GROUP)
					{
						GroupData *group;

						// See if group is open
						if ((group = backdrop_find_group(object)))
						{
							// Update window position
							*((struct IBox *)&object->icon->do_DrawerData->dd_NewWindow.LeftEdge) = group->dimensions;
						}
					}

					// Otherwise go through listers
					else
						for (ipc = (IPCData *)GUI->lister_list.list.lh_Head; ipc->node.mln_Succ;
							 ipc = (IPCData *)ipc->node.mln_Succ)
						{
							// Get lister
							lister = IPCDATA(ipc);

							// Is lister from this icon?
							if (lister->backdrop == object)
							{
								// Update lister
								PositionUpdate(lister, POSUPF_SAVE);
								break;
							}
						}
				}

				// Get position
				x = object->pos.Left;
				y = object->pos.Top;
			}

			// AppIcon?
			if (object->type == BDO_APP_ICON)
			{
				leftout_record *left;

				// Lock position list
				lock_listlock(&GUI->positions, TRUE);

				// Look for entry for icon
				for (left = (leftout_record *)GUI->positions.list.lh_Head; left->node.ln_Succ;
					 left = (leftout_record *)left->node.ln_Succ)
				{
					// Leftout?
					if (left->node.ln_Type == PTYPE_APPICON)
					{
						// Match this icon?
						if (strncmp(left->icon_label, object->name, sizeof(left->icon_label) - 1) == 0)
							break;
					}
				}

				// Didn't find one?
				if (!(left->node.ln_Succ) && !unsnapshot)
				{
					// Create a new entry
					if ((left = AllocMemH(GUI->position_memory, sizeof(leftout_record))))
					{
						// Fill out entry
						stccpy(left->icon_label, object->name, sizeof(left->icon_label));
						left->node.ln_Name = left->name;
						left->node.ln_Type = PTYPE_APPICON;

						// Add to list
						AddTail((struct List *)&GUI->positions, (struct Node *)left);

						// Written even if dropped at 0,0, where the empty record already is
						savepos = 1;
					}
				}

				// Got one?
				if (left->node.ln_Succ)
				{
					// Unsnapshot?
					if (unsnapshot)
					{
						// Remove entry and free it
						Remove((struct Node *)left);
						FreeMemH(left);
					}

					// Update entry
					else
					{
						ULONG iflags;

						// Adjust for borders?
						if (!((iflags = GetIconFlags(object->icon)) & ICONF_BORDER_OFF) &&
							(!(environment->env->desktop_flags & DESKTOPF_NO_BORDERS) || (iflags & ICONF_BORDER_ON)))
						{
							// Shift back by border size
							x -= ICON_BORDER_X;
							y -= ICON_BORDER_Y_TOP;
						}

						// Save position
						if (!automatic || left->icon_x != x || left->icon_y != y || left->flags & LEFTOUTF_NO_POSITION)
							savepos = 1;
						left->icon_x = x;
						left->icon_y = y;
						left->flags &= ~LEFTOUTF_NO_POSITION;
					}

					// Set flag to save positions
					if (unsnapshot)
						savepos = 1;
				}

				// Can't snapshot for some reason
				else if (!unsnapshot)
					beep = 1;

				// Unlock position list
				unlock_listlock(&GUI->positions);
			}

			// Left-out on desktop?
			else if (object->type == BDO_LEFT_OUT && !(object->flags & BDOF_DESKTOP_FOLDER) &&
					 info->flags & BDIF_MAIN_DESKTOP)
			{
				leftout_record *left;

				// Lock position list
				lock_listlock(&GUI->positions, 0);

				// Look for entry for icon
				for (left = (leftout_record *)GUI->positions.list.lh_Head; left->node.ln_Succ;
					 left = (leftout_record *)left->node.ln_Succ)
				{
					// Leftout?
					if (left->node.ln_Type == PTYPE_LEFTOUT)
					{
						// Match this icon?
						if (object->misc_data == (IPTR)left)
							break;
					}
				}

				// Got one?
				if (left->node.ln_Succ)
				{
					// Save position
					if (!automatic || left->icon_x != x || left->icon_y != y || left->flags & LEFTOUTF_NO_POSITION)
						savepos = 1;
					left->icon_x = x;
					left->icon_y = y;
					left->flags &= ~LEFTOUTF_NO_POSITION;
				}

				// Must be temporary
				else
					beep = !automatic;

				// Unlock position list
				unlock_listlock(&GUI->positions);
			}

#ifdef DISTINCT_OK
			// Distinct icon positions?
			else if (environment->env->desktop_flags & DESKTOPF_DISTINCT && info->flags & BDIF_MAIN_DESKTOP)
			{
				// Snapshot icon for this environment
				desktop_snapshot_icon(object, x, y);
				save_env = 1;
			}
#endif

			// Group icon?
			else if (info->flags & BDIF_GROUP)
			{
				// Snapshot in group
				group_snapshot_icon(info, object, x, y);
			}

			// Only the new place to save?
			else if (automatic)
			{
				if ((written = snapshot_write_place(object, x, y)))
					snapshot_reload(info, object);
			}

			// Save to icon
			else
			{
				snapshot_set_position(object->icon, unsnapshot, x, y);

				// Get icon lock
				if ((lock = backdrop_icon_lock(object)))
				{
					// Change directory
					old = CurrentDir(lock);

					// Save this object out
					if (!(WriteIcon((object->icon->do_Type == WBDISK) ? "Disk" : object->name, object->icon)))
						beep = 1;

					// Success
					else
						snapshot_reload(info, object);

					// Restore directory
					CurrentDir(old);
					UnLock(lock);
				}
			}

			// Automatically, only count what was written
			if (!automatic || written)
				++count;
		}

		// Icon supplied?
		if (icon)
			break;
	}

	// Failed to do anything?
	if (!count && beep)
		DisplayBeep(info->window->WScreen);

	// Unlock group list
	unlock_listlock(&GUI->group_list);

	// Unlock backdrop list
	unlock_listlock(&info->objects);

	// Unlock lister list
	unlock_listlock(&GUI->lister_list);

#ifdef DISTINCT_OK
	// Save environment file?
	if (save_env && environment->env->flags & ENVF_CHANGED)
	{
		// Save environment
		if (environment_save(environment, environment->path, 0, 0))
			environment->env->flags &= ~ENVF_CHANGED;
	}
#endif

	// Save positions?
	if (savepos)
	{
		// Lock list
		lock_listlock(&GUI->positions, 0);

		// Save list
		SavePositions(&GUI->positions.list, GUI->position_name);

		// Unlock list
		unlock_listlock(&GUI->positions);
	}

	// If this is a lister, update its datestamp
	if (info->lister && (count || !automatic))
		update_buffer_stamp(info->lister);
}

// Snapshot objects
void backdrop_snapshot(BackdropInfo *info, BOOL unsnapshot, BOOL all, BackdropObject *icon)
{
	snapshot_objects(info, unsnapshot, all, icon, FALSE);
}

// Save the positions of the icons that were just dragged, if the option is on
void backdrop_auto_snapshot(BackdropInfo *info)
{
	struct Process *proc;
	APTR window_ptr;

	if (!(environment->env->env_flags & ENVF_AUTO_SNAPSHOT))
		return;

	// Custom handlers (FTP, archives) only hear about an explicit Snapshot
	if (info->lister && (!info->lister->cur_buffer || info->lister->cur_buffer->buf_CustomHandler[0]))
		return;

	// In the list of caches or devices an entry is not where its icon is
	if (info->lister && info->lister->cur_buffer == info->lister->special_buffer)
		return;

	// No requesters for a disk that is missing or can't be written
	proc = (struct Process *)FindTask(0);
	window_ptr = proc->pr_WindowPtr;
	proc->pr_WindowPtr = (APTR)-1;

	snapshot_objects(info, FALSE, FALSE, 0, TRUE);

	proc->pr_WindowPtr = window_ptr;
}
