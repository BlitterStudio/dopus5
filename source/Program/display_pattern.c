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

#define NUM_PATTERNS 3
#define DISPLAY_FIP_KNOWN_MASK \
	(PATF_LOCK | PATF_RANDOM | PATF_STRETCH | PATF_CENTER | PATF_TILE | PATF_FILL | 0x03000000 | 0x00030000)

// Picture layout bits in the AmigaOS WBPattern PTRN flags.
#define DISPLAY_WBP_LAYOUT_MASK 0x3000
#define DISPLAY_WBP_CENTERED 0x1000
#define DISPLAY_WBP_SCALED 0x2000
#define DISPLAY_WBP_INTERPOLATED 0x3000

static ULONG display_prepare_fastiprefs_flags(ULONG flags)
{
#ifdef __AROS__
	ULONG swapped = AROS_BE2LONG(flags);

	if ((swapped & ~DISPLAY_FIP_KNOWN_MASK) < (flags & ~DISPLAY_FIP_KNOWN_MASK))
		return swapped;
#endif

	return flags;
}

static BOOL display_wbpattern_prefs_valid(struct WBPatternPrefs *prefs, ULONG chunk_size)
{
	if (chunk_size < sizeof(struct WBPatternPrefs))
		return FALSE;
	if (prefs->wbp_Which > WBP_SCREEN)
		return FALSE;
	if (prefs->wbp_DataLength > chunk_size - sizeof(struct WBPatternPrefs))
		return FALSE;
	if ((prefs->wbp_Flags & WBPF_PATTERN) && prefs->wbp_Depth > MAXDEPTH)
		return FALSE;
	return TRUE;
}

static BOOL display_prepare_wbpattern_prefs(struct WBPatternPrefs *prefs, ULONG chunk_size, BOOL *swapped)
{
	*swapped = FALSE;
	if (display_wbpattern_prefs_valid(prefs, chunk_size))
		return TRUE;

#ifdef __AROS__
	{
		struct WBPatternPrefs fixed;
		short a;

		fixed = *prefs;
		for (a = 0; a < 4; a++)
			fixed.wbp_Reserved[a] = AROS_BE2LONG(fixed.wbp_Reserved[a]);
		fixed.wbp_Which = AROS_BE2WORD(fixed.wbp_Which);
		fixed.wbp_Flags = AROS_BE2WORD(fixed.wbp_Flags);
		fixed.wbp_DataLength = AROS_BE2WORD(fixed.wbp_DataLength);

		if (display_wbpattern_prefs_valid(&fixed, chunk_size))
		{
			*prefs = fixed;
			*swapped = TRUE;
			return TRUE;
		}
	}
#endif

	return FALSE;
}

static void display_prepare_wbpattern_data(struct WBPatternPrefs *prefs, char *data, BOOL swapped)
{
#ifdef __AROS__
	if (swapped && data && (prefs->wbp_Flags & WBPF_PATTERN))
	{
		UWORD *words = (UWORD *)data;
		ULONG count = prefs->wbp_DataLength / sizeof(UWORD);
		ULONG a;

		for (a = 0; a < count; a++)
			words[a] = AROS_BE2WORD(words[a]);
	}
#else
	(void)prefs;
	(void)data;
	(void)swapped;
#endif
}

static ULONG display_wbpattern_layout(UWORD prefs_flags, ULONG fastiprefs_flags, short which)
{
	switch (prefs_flags & DISPLAY_WBP_LAYOUT_MASK)
	{
	case DISPLAY_WBP_CENTERED:
		return PATF_CENTER;
	case DISPLAY_WBP_SCALED:
	case DISPLAY_WBP_INTERPOLATED:
		return (which == PATTERN_MAIN) ? PATF_STRETCH : 0;
	}

	if (which == PATTERN_MAIN && (fastiprefs_flags & PATF_STRETCH))
		return PATF_STRETCH;
	return fastiprefs_flags & PATF_CENTER;
}

static void display_watch_pattern(struct NotifyRequest **watch, char *path)
{
	if (*watch && (!path || stricmp((*watch)->nr_Name, path) != 0))
	{
		stop_file_notify(*watch);
		*watch = 0;
	}
	if (path && !*watch)
		*watch = start_file_notify(path, NOTIFY_PATTERN_CHANGED, GUI->appmsg_port);
}

static char *display_wbpattern_file(void)
{
	char *fallback =
		(((struct Library *)IntuitionBase)->lib_Version < 39) ? "env:sys/wb.pat" : "env:sys/wbpattern.prefs";
	char *custom = environment->env->backdrop_prefs;
	BPTR lock = 0;

	// Keep watching an alternate path even while it does not exist.
	if (*custom && stricmp(custom, fallback) != 0)
	{
		display_watch_pattern(&GUI->pattern_notify, custom);
		lock = Lock(custom, ACCESS_READ);
	}
	else
		display_watch_pattern(&GUI->pattern_notify, 0);

	if (lock)
	{
		UnLock(lock);
		display_watch_pattern(&GUI->pattern_fallback_notify, 0);
		return custom;
	}
	display_watch_pattern(&GUI->pattern_fallback_notify, fallback);
	return fallback;
}

// Take the pattern lock (see close_display()). FALSE, without the lock, if the
// screen has gone: patterns are freed with it, and display_open() starts a new
// pattern process for the next display, as this one may still be in the list
static BOOL display_lock_pattern(void)
{
	ObtainSemaphore(&GUI->pattern_lock);
	if (GUI->screen_pointer)
		return TRUE;
	GUI->pattern_gave_up = TRUE;
	ReleaseSemaphore(&GUI->pattern_lock);
	return FALSE;
}

// display_update_pattern() waits for the main process and the listers, which may
// be closing the display; never hold the pattern lock across it. FALSE, without
// the lock, if the display was closed meanwhile; *restart is set if another one
// is already open, as display_open() leaves its patterns to this process
static BOOL display_update_pattern_unlocked(short which, short valid, ULONG generation, BOOL *restart)
{
	ReleaseSemaphore(&GUI->pattern_lock);

	// The main process did not take it, as it is quitting this process: it
	// may still draw with the pattern, which close_display() frees
	if (!display_update_pattern(which, valid))
		return FALSE;
	if (!display_lock_pattern())
		return FALSE;
	if (GUI->pattern_generation == generation)
		return TRUE;
	ReleaseSemaphore(&GUI->pattern_lock);
	*restart = TRUE;
	return FALSE;
}

// Free the pattern data not yet handed to GUI->pattern, when the display goes
static void display_free_pattern_data(char **data, short from)
{
	for (; from < NUM_PATTERNS; from++)
		FreeVec(data[from]);
	GUI->pattern_main_pending = FALSE;
}

static short display_get_pattern_once(BOOL use_custom, BOOL *restart);

// Get backdrop pattern
short display_get_pattern(BOOL use_custom)
{
	BOOL restart;
	short change;

	// Start again if the display was closed and opened again under us
	do
	{
		restart = FALSE;
		change = display_get_pattern_once(use_custom, &restart);
	} while (restart);

	return change;
}

static short display_get_pattern_once(BOOL use_custom, BOOL *restart)
{
	APTR iff;
	BPTR file;
	struct WBPatternPrefs pattern[NUM_PATTERNS];
	short a;
	char *data[NUM_PATTERNS], *filename;
	short change = 0;
	ULONG flags = 0;
	ULONG generation;
	ULONG options;
	BOOL use_wbpattern;

	// Display closed (or closing)?
	if (!display_lock_pattern())
	{
		GUI->pattern_main_pending = FALSE;
		return 0;
	}

	// The display this load is for
	generation = GUI->pattern_generation;

	// Copy from system fields to custom fields (if custom field is empty, or custom flag is not set)
	for (a = 0; a < 4; a++)
	{
		if (!GUI->env_BackgroundPic[a][0] || !use_custom)
		{
			strcpy(GUI->env_BackgroundPic[a], environment->env->env_BackgroundPic[a]);
			GUI->env_BackgroundFlags[a] = environment->env->env_BackgroundFlags[a];
			GUI->env_BackgroundBorderColour[a] = environment->env->env_BackgroundBorderColour[a];
		}
	}

	options = environment->env->display_options;
	use_wbpattern = (options & DISPOPTF_USE_WBPATTERN) != 0;
	if (!use_wbpattern || (options & DISPOPTF_NO_BACKDROP))
	{
		display_watch_pattern(&GUI->pattern_notify, 0);
		display_watch_pattern(&GUI->pattern_fallback_notify, 0);
	}

	// Pattern disabled?
	if (options & DISPOPTF_NO_BACKDROP)
	{
		// No main backdrop to wait for
		GUI->pattern_main_pending = FALSE;

		// Check both patterns are invalid
		for (a = 0; a < NUM_PATTERNS; a++)
		{
			// Is pattern valid?
			if (GUI->pattern[a].valid)
			{
				// Clear existing pattern
				if (!display_update_pattern_unlocked(a, 0, generation, restart))
					return 0;

				// Free pattern data
				FreeVec(GUI->pattern[a].data);
				GUI->pattern[a].data = 0;

				// Free pattern
				FreePattern(&GUI->pattern[a]);
			}
		}

		ReleaseSemaphore(&GUI->pattern_lock);
		return 0;
	}

	// Use pattern prefs?
	if (use_wbpattern)
	{
		filename = display_wbpattern_file();

		// Initialise pattern and data pointers
		for (a = 0; a < NUM_PATTERNS; a++)
		{
			pattern[a] = GUI->pattern[a].prefs;
			data[a] = 0;
		}

		// Try to open wbpattern prefs file
		if (((struct Library *)IntuitionBase)->lib_Version >= 39 && (iff = IFFOpen(filename, IFF_READ, ID_PREF)))
		{
			ULONG id;

			// Scan for chunks we know and love
			while ((id = IFFNextChunk(iff, 0)))
			{
				// FastIPrefs FIP0 chunk?
				if (id == ID_FIP0)
				{
					// Get flags
					if (IFFReadChunkBytes(iff, &flags, sizeof(flags)) == sizeof(flags))
						flags = display_prepare_fastiprefs_flags(flags);
				}

				// PTRN chunk?
				else if (id == ID_PTRN)
				{
					struct WBPatternPrefs *prefs;
					LONG chunk_size;
					BOOL swapped;

					// Allocate space for chunk
					chunk_size = IFFChunkSize(iff);
					if (chunk_size >= (LONG)sizeof(struct WBPatternPrefs) && (prefs = AllocVec(chunk_size, MEMF_CLEAR)))
					{
						// Read chunk
						if (IFFReadChunkBytes(iff, prefs, chunk_size) != chunk_size)
						{
							FreeVec(prefs);
							continue;
						}

						// Pattern we can handle?
						if (display_prepare_wbpattern_prefs(prefs, chunk_size, &swapped) &&
							(prefs->wbp_Which == WBP_ROOT || prefs->wbp_Which == WBP_DRAWER))
						{
							// Copy data
							CopyMem((char *)prefs, (char *)&pattern[prefs->wbp_Which], sizeof(struct WBPatternPrefs));

							// Allocate pattern data
							if (prefs->wbp_DataLength > 0 &&
								(data[prefs->wbp_Which] = AllocVec(prefs->wbp_DataLength + 1, MEMF_CLEAR)))
							{
								// Copy pattern data
								CopyMem((char *)(prefs + 1), data[prefs->wbp_Which], prefs->wbp_DataLength);
								display_prepare_wbpattern_data(prefs, data[prefs->wbp_Which], swapped);
							}
						}

						// Free chunk
						FreeVec(prefs);
					}
				}
			}

			// Close iff file
			IFFClose(iff);
		}

		// Couldn't find it, try for wb.pat
		else if (((struct Library *)IntuitionBase)->lib_Version < 39 && (file = Open(filename, MODE_OLDFILE)))
		{
			// Allocate pattern data
			if ((data[PATTERN_MAIN] = AllocVec(96, MEMF_CLEAR)))
			{
				// Skip forwards
				Seek(file, 20, OFFSET_CURRENT);

				// Read pattern
				if ((Read(file, data[PATTERN_MAIN], 96)) < 96)
				{
					FreeVec(data[PATTERN_MAIN]);
					data[PATTERN_MAIN] = 0;
				}

				// Fill out WBPatternPrefs
				else
				{
					pattern[PATTERN_MAIN].wbp_Flags = WBPF_PATTERN;
					pattern[PATTERN_MAIN].wbp_Depth = GUI->screen_pointer->RastPort.BitMap->Depth;
					if (pattern[PATTERN_MAIN].wbp_Depth > MAXDEPTH)
						pattern[PATTERN_MAIN].wbp_Depth = MAXDEPTH;
				}
			}

			// Close file
			Close(file);
		}
	}

	// Otherwise, under 39 user-defined pictures
	else if (((struct Library *)GfxBase)->lib_Version >= 39)
	{
		short pat;

		// Do both patterns
		for (pat = 0; pat < NUM_PATTERNS; pat++)
		{
			// Got valid picture?
			if (GUI->env_BackgroundPic[pat][0])
			{
				// Fill out WBPatternPrefs
				pattern[pat].wbp_Flags = 0;
				pattern[pat].wbp_Which = pat;
				pattern[pat].wbp_DataLength = strlen(GUI->env_BackgroundPic[pat]);
				if ((data[pat] = AllocVec(pattern[pat].wbp_DataLength + 1, 0)))
					strcpy(data[pat], GUI->env_BackgroundPic[pat]);
			}

			// Set to no pattern
			else
			{
				// Fill out WBPatternPrefs
				pattern[pat].wbp_Flags = WBPF_PATTERN;
				pattern[pat].wbp_DataLength = 0;
				data[pat] = 0;
			}
		}
	}

	// Otherwise, default to no pattern
	else
	{
		short pat;

		// Do both patterns
		for (pat = 0; pat < NUM_PATTERNS; pat++)
		{
			// Fill out WBPatternPrefs
			pattern[pat].wbp_Flags = WBPF_PATTERN;
			pattern[pat].wbp_DataLength = 0;
			data[pat] = 0;
		}
	}

	// Go through both patterns
	for (a = 0; a < NUM_PATTERNS; a++)
	{
		short diff = 0;
		short precision = 0;
		ULONG layout = 0;

		// Using Opus settings?
		if (!use_wbpattern)
		{
			// Get precision
			if (GUI->env_BackgroundFlags[a] & ENVBF_PRECISION_NONE)
				precision = -1;
			else if (GUI->env_BackgroundFlags[a] & ENVBF_PRECISION_GUI)
				precision = 2;
			else if (GUI->env_BackgroundFlags[a] & ENVBF_PRECISION_ICON)
				precision = 1;
			else if (GUI->env_BackgroundFlags[a] & ENVBF_PRECISION_EXACT)
				precision = 3;

			if (a == PATTERN_MAIN && (GUI->env_BackgroundFlags[a] & ENVBF_STRETCH_PIC))
				layout = PATF_STRETCH;
			else if (GUI->env_BackgroundFlags[a] & ENVBF_CENTER_PIC)
				layout = PATF_CENTER;
		}

		// Maybe set in prefs
		else
		{
			precision = (a == PATTERN_MAIN) ? PATF_WB_MODE(flags) : PATF_LISTER_MODE(flags);
			if (!(pattern[a].wbp_Flags & WBPF_PATTERN))
				layout = display_wbpattern_layout(pattern[a].wbp_Flags, flags, a);
		}

		// Valid data?
		if (data[a])
		{
			// No last pattern?
			if (!GUI->pattern[a].data)
			{
				diff = 1;
			}

			// Changed from pattern to picture or vice versa?
			else if ((pattern[a].wbp_Flags & WBPF_PATTERN && !(GUI->pattern[a].prefs.wbp_Flags & WBPF_PATTERN)) ||
					 (!(pattern[a].wbp_Flags & WBPF_PATTERN) && GUI->pattern[a].prefs.wbp_Flags & WBPF_PATTERN))
			{
				diff = 1;
			}

			// Pattern pattern?
			else if (pattern[a].wbp_Flags & WBPF_PATTERN)
			{
				// Different depth?
				if (pattern[a].wbp_Depth != GUI->pattern[a].prefs.wbp_Depth)
					diff = 1;

				// Has data changed from the last one?
				else
				{
					short num, d;

					// Get amount of data
					num = PAT_HEIGHT * pattern[a].wbp_Depth;

					// Compare data
					for (d = 0; d < num; d++)
					{
						if (((UWORD *)data[a])[d] != ((UWORD *)GUI->pattern[a].data)[d])
						{
							diff = 1;
							break;
						}
					}
				}
			}

			// Picture?
			else
			{
				// Reload after a failed decode, for a new filename, or for random pictures.
				if (!GUI->pattern[a].bitmap || strcmp(data[a], GUI->pattern[a].data) != 0 || GUI->pattern[a].random)
				{
					diff = 1;
				}

				// Precision changed?
				else if (precision != GUI->pattern[a].precision)
				{
					diff = 1;
				}

				// Reload even if only the layout changed: stretching replaces the bitmap,
				// and picture comments can override the requested layout.
				else if (layout != GUI->pattern[a].picture_layout)
					diff = 1;
			}
		}

		// Had last data?
		else if (GUI->pattern[a].data)
			diff = 1;

		if (diff != 1 && !GUI->pattern[a].border_from_comment)
		{
			// Border pen changed?
			if ((GUI->env_BackgroundFlags[a] & ENVBF_USE_COLOUR && GUI->pattern[a].border_pen == 0) ||
				(!(GUI->env_BackgroundFlags[a] & ENVBF_USE_COLOUR) && GUI->pattern[a].border_pen != 0))
			{
				diff = 3;
			}
			else if (GUI->pattern[a].border_pen != 0 && GUI->env_BackgroundFlags[a] & ENVBF_USE_COLOUR)
			{
				ULONG col[3];
				GetPalette32(&GUI->screen_pointer->ViewPort,
							 col,
							 1,
							 (GUI->pattern[a].border_pen == -1) ? 0 : GUI->pattern[a].border_pen);
				if (ENVBF_COL_R_GET(col[0]) != ENVBF_COL_R_GET(GUI->env_BackgroundBorderColour[a]) ||
					ENVBF_COL_R_GET(col[1]) != ENVBF_COL_G_GET(GUI->env_BackgroundBorderColour[a]) ||
					ENVBF_COL_R_GET(col[2]) != ENVBF_COL_B_GET(GUI->env_BackgroundBorderColour[a]))
				{
					diff = 3;
				}
			}
		}

		// Has it changed?
		if (diff)
		{
			// Existing pattern valid?
			if (GUI->pattern[a].valid)
			{
				// Clear existing patterns
				if (!display_update_pattern_unlocked(a, 0, generation, restart))
				{
					display_free_pattern_data(data, a);
					return change;
				}
			}

			// Reload changed picture or pattern data
			if (diff == 1)
			{
				// Free existing pattern
				FreePattern(&GUI->pattern[a]);
				FreeVec(GUI->pattern[a].data);

				// Copy pattern and data pointer
				GUI->pattern[a].prefs = pattern[a];
				GUI->pattern[a].data = data[a];

				GUI->pattern[a].picture_layout = layout;
				GUI->pattern[a].flags = layout;
				GUI->pattern[a].precision = precision;

				// Initialise pattern
				GetPattern(&GUI->pattern[a],
						   GUI->screen_pointer,
						   GUI->env_BackgroundBorderColour[a] | (GUI->env_BackgroundFlags[a] & ENVBF_USE_COLOUR));
			}

			// A border-only change does not need to reload the image.
			else
			{
				// Initialise pattern colour
				GetPatternBorder(&GUI->pattern[a],
								 GUI->screen_pointer,
								 GUI->env_BackgroundBorderColour[a] | (GUI->env_BackgroundFlags[a] & ENVBF_USE_COLOUR));
				FreeVec(data[a]);
			}

			// Install new pattern
			if (!display_update_pattern_unlocked(a, 1, generation, restart))
			{
				display_free_pattern_data(data, a + 1);
				return change;
			}
		}

		// If not, free data
		else
			FreeVec(data[a]);

		// Main backdrop settled; display_open() can stop waiting for it
		if (a == PATTERN_MAIN)
			GUI->pattern_main_pending = FALSE;
	}

	ReleaseSemaphore(&GUI->pattern_lock);
	return change;
}

// Free backdrop pattern
void display_free_pattern(void)
{
	short a;

	// Go through both patterns
	for (a = PATTERN_MAIN; a <= PATTERN_REQ; a++)
	{
		// Free pattern data
		FreeVec(GUI->pattern[a].data);
		GUI->pattern[a].data = 0;

		// Free pattern
		FreePattern(&GUI->pattern[a]);
	}
}

// Signal with pattern update; FALSE if the main process did not take it
BOOL display_update_pattern(short which, short valid)
{
	// Main pattern changed?
	if (which == PATTERN_MAIN)
	{
		// Send refresh command
		IPTR res = IPC_Command(&main_ipc, LISTER_BACKFILL_CHANGE, valid, 0, 0, REPLY_NO_PORT);

		if (res == 0 || res == IPC_ABORT)
			return FALSE;
	}

	// Redraw listers and groups if they need it
	else if (which == PATTERN_LISTER)
	{
		IPC_ListCommand(&GUI->lister_list, LISTER_BACKFILL_CHANGE, valid, 0, TRUE);
		IPC_ListCommand(&GUI->group_list, LISTER_BACKFILL_CHANGE, valid, 0, TRUE);
	}

	return TRUE;
}
