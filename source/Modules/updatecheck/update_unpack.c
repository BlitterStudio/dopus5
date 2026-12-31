/*

Directory Opus 5
Copyright 2026 Dimitris Panokostas

This program is free software; you can redistribute it and/or
modify it under the terms of the AROS Public License version 1.1.

*/

// Unpacks the release archive with xadmaster.library, or with LhA if that is
// missing or changes the file names.

#include "updatecheck.h"

#ifndef UPDATE_BY_HAND

#include <proto/xadmaster.h>

#define LHA_COMMAND "C:LhA"

struct xadMasterBase *xadMasterBase = NULL;
#ifdef __amigaos4__
struct XadMasterIFace *IXadMaster = NULL;
#endif

static long update_xad_files(update_data *data, struct xadArchiveInfo *info)
{
	struct xadFileInfo *file;
	ULONG count = 0;
	BOOL script = FALSE;

	for (file = info->xai_FileInfo; file; file = file->xfi_Next)
	{
		++count;
		if (!strcmp(file->xfi_FileName, INSTALL_SCRIPT))
			script = TRUE;
	}

	// The LhA client in xadmaster.library 12.1 turns spaces in names into underscores
	if (!script)
		return MSG_UNPACK_ERROR;

	SetProgressWindowTags(data->progress, PW_FileCount, count, TAG_END);

	for (file = info->xai_FileInfo, count = 1; file; file = file->xfi_Next, count++)
	{
		if (update_check_abort(data))
			return UPDATE_ABORTED;

		// Drawers are made for the files in them. Some have only a "/" at the end of the
		// name to tell.
		if ((file->xfi_Flags & XADFIF_DIRECTORY) || !*FilePart(file->xfi_FileName))
			continue;

		stccpy(data->path, data->drawer, sizeof(data->path));
		if (!update_safe_path(file->xfi_FileName) || !AddPart(data->path, file->xfi_FileName, sizeof(data->path)))
			return MSG_UNPACK_ERROR;

		SetProgressWindowTags(data->progress,
							  PW_FileName,
							  (IPTR)FilePart(file->xfi_FileName),
							  PW_FileNum,
							  count,
							  TAG_END);

		if (xadFileUnArc(info,
						 XAD_ENTRYNUMBER,
						 file->xfi_EntryNumber,
						 XAD_OUTFILENAME,
						 (IPTR)data->path,
						 XAD_MAKEDIRECTORY,
						 TRUE,
						 XAD_OVERWRITE,
						 TRUE,
						 TAG_DONE))
			return MSG_UNPACK_ERROR;

		// xadmaster.library leaves the protection bits to its callers
		SetProtection(data->path, file->xfi_Protection & ~FIBF_ARCHIVE);
	}

	return 0;
}

static long update_unpack_xad(update_data *data)
{
	struct xadArchiveInfo *info;
	long error = MSG_UNPACK_ERROR;

	if (!(xadMasterBase = (struct xadMasterBase *)OpenLibrary(XADNAME, 7)))
		return error;
#ifdef __amigaos4__
	if ((IXadMaster = (struct XadMasterIFace *)GetInterface((struct Library *)xadMasterBase, "main", 1, NULL)))
#endif
	{
		if ((info = xadAllocObject(XADOBJ_ARCHIVEINFO, (IPTR)NULL)))
		{
			if (!xadGetInfo(info, XAD_INFILENAME, (IPTR)data->archive, TAG_DONE))
			{
				error = update_xad_files(data, info);
				xadFreeInfo(info);
			}
			xadFreeObjectA(info, NULL);
		}
#ifdef __amigaos4__
		DropInterface((struct Interface *)IXadMaster);
		IXadMaster = NULL;
#endif
	}

	CloseLibrary((struct Library *)xadMasterBase);
	xadMasterBase = NULL;
	return error;
}

static BOOL update_exists(char *name)
{
	BPTR lock;

	if (!(lock = Lock(name, ACCESS_READ)))
		return FALSE;
	UnLock(lock);
	return TRUE;
}

static long update_unpack_lha(update_data *data)
{
	BPTR in, out;
	long result = -1;

	if (!update_exists(LHA_COMMAND))
		return MSG_UNPACK_ERROR;

	snprintf(data->message,
			 sizeof(data->message),
			 LHA_COMMAND " -q -m x \"%s\" \"%s/\"",
			 data->archive,
			 data->drawer);

	in = Open("NIL:", MODE_OLDFILE);
	out = Open("NIL:", MODE_NEWFILE);
	if (in && out)
		result = SystemTags(data->message, SYS_Input, (IPTR)in, SYS_Output, (IPTR)out, NP_StackSize, 32768, TAG_END);
	if (in)
		Close(in);
	if (out)
		Close(out);

	return (result) ? MSG_UNPACK_ERROR : 0;
}

// Unpack data->archive to data->drawer
long update_unpack(update_data *data)
{
	BPTR lock;
	long error;

	// It can be there from an earlier try
	if (!update_exists(data->drawer))
	{
		if (!(lock = CreateDir(data->drawer)))
			return MSG_UNPACK_ERROR;
		UnLock(lock);
	}

	if ((error = update_unpack_xad(data)) == MSG_UNPACK_ERROR)
		error = update_unpack_lha(data);
	return error;
}

#endif /* !UPDATE_BY_HAND */
