/*

Directory Opus 5
Copyright 2026 Dimitris Panokostas

This program is free software; you can redistribute it and/or
modify it under the terms of the AROS Public License version 1.1.

*/

// Compares the running program with the latest release on Aminet and offers to
// download it from GitHub or Aminet, unpack it and start its Installer script. On
// 64-bit AROS it only compares.

#include "updatecheck.h"

ModuleInfo module_info = {1, "updatecheck.module", "updatecheck.catalog", 0, 0};

// Show data->message with one to three buttons. Returns the number of the button, 0 for
// the last one; button2 and button3 can be 0.
static short update_ask(update_data *data, ULONG button1, ULONG button2, ULONG button3)
{
	return AsyncRequestTags(data->ipc,
							REQTYPE_SIMPLE,
							0,
							0,
							0,
							AR_Screen,
							(IPTR)data->screen,
							AR_Title,
							(IPTR)GetString(locale, MSG_UPDATE_TITLE),
							AR_Message,
							(IPTR)data->message,
							AR_Button,
							(IPTR)GetString(locale, button1),
							(button2) ? AR_Button : TAG_END,
							(IPTR)((button2) ? GetString(locale, button2) : 0),
							(button3) ? AR_Button : TAG_END,
							(IPTR)((button3) ? GetString(locale, button3) : 0),
							TAG_END);
}

// Has the user pressed Abort, or does Opus want to quit?
BOOL update_check_abort(update_data *data)
{
	IPCMessage *msg;

	while ((msg = (IPCMessage *)GetMsg(data->ipc->command_port)))
	{
		if (msg->command == IPC_ABORT || msg->command == IPC_QUIT)
			data->aborted = TRUE;
		IPC_Reply(msg);
	}

	if (CheckProgressAbort(data->progress))
		data->aborted = TRUE;
	return data->aborted;
}

static void update_open_progress(update_data *data, ULONG title, char *site, ULONG flags)
{
	// The signal also breaks a wait in the TCP/IP stack
	SetSignal(0, SIGBREAKF_CTRL_C);
	data->progress = OpenProgressWindowTags(PW_Screen,
											(IPTR)data->screen,
											PW_Title,
											(IPTR)GetString(locale, title),
											PW_Info,
											(IPTR)site,
											PW_FileName,
											(IPTR)data->release.name,
											PW_FileSize,
											data->release.size,
											PW_FileCount,
											1,
											PW_SigTask,
											(IPTR)FindTask(0),
											PW_SigBit,
											SIGBREAKB_CTRL_C,
											PW_Flags,
											flags | PWF_ABORT,
											TAG_END);
}

static void update_close_progress(update_data *data)
{
	CloseProgressWindow(data->progress);
	data->progress = 0;
}

static void update_show_error(update_data *data, long error)
{
	const char *site = data->secure ? "GitHub" : "Aminet";

	switch (error)
	{
	case UPDATE_ABORTED:
		return;
	case MSG_BAD_ANSWER:
		snprintf(data->message, sizeof(data->message), GetString(locale, error), site, (long)data->http_status);
		break;
	case MSG_UNPACK_ERROR:
		snprintf(data->message, sizeof(data->message), GetString(locale, error), data->archive);
		break;
	case MSG_NO_INSTALLER:
		snprintf(data->message, sizeof(data->message), GetString(locale, error), data->drawer);
		break;
	case MSG_NO_CONNECTION:
	case MSG_CONNECTION_LOST:
		snprintf(data->message, sizeof(data->message), GetString(locale, error), site);
		break;
	default:
		stccpy(data->message, GetString(locale, error), sizeof(data->message));
		break;
	}
	update_ask(data, MSG_OK, 0, 0);
}

// Is the release newer than the running program? Development versions can be the newer ones.
static BOOL update_is_newer(update_data *data)
{
	if (data->release.version != data->version)
		return data->release.version > data->version;
	return data->release.revision > data->revision;
}

#ifndef UPDATE_BY_HAND

// Ask where to put the archive, and build its path and that of its drawer
static BOOL update_choose_drawer(update_data *data)
{
	struct FileRequester *req;
	BOOL ok = FALSE;

	if ((req = AllocAslRequestTags(ASL_FileRequest,
								   ASLFR_Screen,
								   (IPTR)data->screen,
								   ASLFR_TitleText,
								   (IPTR)GetString(locale, MSG_CHOOSE_DRAWER),
								   ASLFR_InitialDrawer,
								   (IPTR) "RAM:",
								   ASLFR_DrawersOnly,
								   TRUE,
								   ASLFR_DoSaveMode,
								   TRUE,
								   TAG_END)))
	{
		if (AslRequest(req, 0) && strlen(req->fr_Drawer) < sizeof(data->archive))
		{
			strcpy(data->archive, req->fr_Drawer);
			ok = AddPart(data->archive, data->release.name, sizeof(data->archive));
		}
		FreeAslRequest(req);
	}

	// The drawer is the name without ".lha"
	if (ok)
		stccpy(data->drawer, data->archive, strlen(data->archive) - 3);
	return ok;
}

// Download, unpack and install the release
static long update_install(update_data *data, long (*download)(update_data *))
{
	long error;

	if (!update_choose_drawer(data))
		return 0;

	update_open_progress(data, MSG_DOWNLOADING, 0, PWF_FILENAME | PWF_FILESIZE | PWF_GRAPH);
	error = download(data);
	update_close_progress(data);
	if (error)
		return error;

	update_open_progress(data, MSG_UNPACKING, 0, PWF_FILENAME | PWF_GRAPH);
	error = update_unpack(data);
	update_close_progress(data);
	if (error)
		return error;

	snprintf(data->message, sizeof(data->message), GetString(locale, MSG_READY), data->drawer);
	if (!update_ask(data, MSG_INSTALL, MSG_LATER, 0))
		return 0;

	// Start it like a double-click on its icon. The launcher splits names at spaces.
	stccpy(data->path, data->drawer, sizeof(data->path));
	AddPart(data->path, INSTALL_SCRIPT, sizeof(data->path));
	snprintf(data->message, sizeof(data->message), "\"%s\"", data->path);
	return WB_Launch(data->message, 0, LAUNCH_REPLY) ? 0 : MSG_NO_INSTALLER;
}

#ifdef UPDATE_HAVE_TLS

// Get the release from GitHub, which has the archives and their checksums
static long update_from_github(update_data *data)
{
	struct update_release *release = &data->release;
	long error;

	update_open_progress(data, MSG_CHECKING, "GitHub", PWF_INFO);
	error = update_get_release(data);
	update_close_progress(data);
	if (error)
		return error;

	if (!update_is_newer(data) || !release->has_archive)
	{
		snprintf(data->message, sizeof(data->message), GetString(locale, MSG_NO_ARCHIVE), UPDATE_TARGET);
		update_ask(data, MSG_OK, 0, 0);
		return 0;
	}

	return update_install(data, update_download_github);
}

#endif /* UPDATE_HAVE_TLS */

// Aminet's archives have no version in the name, so give it the one GitHub uses
static long update_from_aminet(update_data *data)
{
	snprintf(data->release.name,
			 sizeof(data->release.name),
			 "DOpus%lu_%lu_" UPDATE_AMINET_TARGET ".lha",
			 data->release.version,
			 data->release.revision);
	return update_install(data, update_download_aminet);
}

// Ask where to download from
static long update_offer(update_data *data)
{
	struct update_release *release = &data->release;
	BOOL github = FALSE;
	short choice;
	long error = 0;

#ifdef UPDATE_HAVE_TLS
	github = update_tls_open(data);
#endif

	snprintf(data->message,
			 sizeof(data->message),
			 GetString(locale, (github) ? MSG_AVAILABLE : MSG_AVAILABLE_AMINET),
			 release->version,
			 release->revision,
			 (unsigned long)data->version,
			 (unsigned long)data->revision);
	if (github)
		choice = update_ask(data, MSG_GITHUB, MSG_AMINET, MSG_CANCEL);
	else if ((choice = update_ask(data, MSG_AMINET, MSG_CANCEL, 0)))
		choice = 2;

	if (choice == 2)
		error = update_from_aminet(data);
#ifdef UPDATE_HAVE_TLS
	else if (choice == 1)
		error = update_from_github(data);

	if (github)
		update_tls_close(data);
#endif
	return error;
}

#endif /* !UPDATE_BY_HAND */

static long update_run(update_data *data)
{
	struct update_release *release = &data->release;
	long error;

	update_open_progress(data, MSG_CHECKING, "Aminet", PWF_INFO);
	error = update_get_version(data);
	update_close_progress(data);
	if (error)
		return error;

	if (!update_is_newer(data))
	{
		snprintf(data->message,
				 sizeof(data->message),
				 GetString(locale, MSG_UP_TO_DATE),
				 (unsigned long)data->version,
				 (unsigned long)data->revision,
				 release->version,
				 release->revision);
		update_ask(data, MSG_OK, 0, 0);
		return 0;
	}

#ifdef UPDATE_BY_HAND
	snprintf(data->message,
			 sizeof(data->message),
			 GetString(locale, MSG_GET_BY_HAND),
			 release->version,
			 release->revision,
			 (unsigned long)data->version,
			 (unsigned long)data->revision,
			 UPDATE_PAGE_URL);
	update_ask(data, MSG_OK, 0, 0);
	return 0;
#else
	return update_offer(data);
#endif
}

// The program passes its version, so that a module from another release compares the right one
int LIBFUNC L_Module_Entry(REG(a0, struct List *files),
						   REG(a1, struct Screen *screen),
						   REG(a2, IPCData *ipc),
						   REG(a3, IPCData *main_ipc),
						   REG(d0, IPTR mod_id),
						   REG(d1, IPTR mod_data))
{
	update_data *data;
	long error;

	if (!(data = AllocVec(sizeof(update_data), MEMF_CLEAR)))
		return 0;

	data->screen = screen;
	data->ipc = ipc;
	data->version = mod_id;
	data->revision = mod_data;

	if (!(error = update_net_open(data)))
	{
		error = update_run(data);
		update_net_close(data);
	}
	if (error)
		update_show_error(data, error);

	FreeVec(data);
	return 1;
}
