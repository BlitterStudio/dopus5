/*

Directory Opus 5
Copyright 2026 Dimitris Panokostas

This program is free software; you can redistribute it and/or
modify it under the terms of the AROS Public License version 1.1.

*/

#ifndef _UPDATECHECK_H
#define _UPDATECHECK_H

#define CATCOMP_NUMBERS
#include "updatecheck.strings"
#include "module_deps.h"
#include "update_parse.h"

// The check reads the version from the readme of our Aminet upload. That works over
// plain HTTP, so it needs no TLS library and no fast processor. The archive can come
// from there too, but nothing proves that it is ours. GitHub is offered first where
// there is a TLS library: its certificate is verified, and it has a checksum.
#ifdef __AROS__
	// Aminet has no other AROS build, but all are released together
	#define UPDATE_AMINET_TARGET "i386-aros"
	#ifndef __i386__
		#define UPDATE_BY_HAND	// Nothing to download from
	#endif
#else
	#include "../ftp/ftp_tls.h"

	#define UPDATE_HAVE_TLS
	#define UPDATE_AMINET_TARGET UPDATE_TARGET
	#define UPDATE_RELEASE_URL "https://api.github.com/repos/BlitterStudio/dopus5/releases/latest"
#endif

#define UPDATE_AMINET_URL "http://aminet.net/util/dopus/DOpus5_" UPDATE_AMINET_TARGET
#define UPDATE_PAGE_URL "https://github.com/BlitterStudio/dopus5/releases"

#define INSTALL_SCRIPT "Install DOpus5"

// Functions that can fail return 0, the ID of the message to show, or this
#define UPDATE_ABORTED (-1)

typedef struct
{
	struct Screen *screen;
	IPCData *ipc;
	APTR progress;
	BOOL aborted;  // By the user, or because Opus quits

	ULONG version;	// Of the running program
	ULONG revision;
	struct update_release release;

	// Connection
	int socket;
	BOOL secure;  // TLS to GitHub, otherwise plain HTTP to Aminet
#ifdef UPDATE_HAVE_TLS
	struct ftp_tls_session tls;
#endif
	int http_status;
	char *body;	 // Start of the body, read along with the headers
	long body_size;

	// What the current request fills
	char *text;
	ULONG text_size;
	BPTR file;
	APTR digest;	// 0 if there is no checksum to compare with
	ULONG file_done;

	char url[2048];	 // GitHub redirects downloads to signed URLs of about 1000 characters
	char headers[16384];
	char buffer[8192];
	char archive[512];
	char drawer[512];
	char path[1024];
	char message[2048];
} update_data;

BOOL update_check_abort(update_data *data);

long update_net_open(update_data *data);
void update_net_close(update_data *data);
long update_get_version(update_data *data);

BOOL update_tls_open(update_data *data);
void update_tls_close(update_data *data);
long update_get_release(update_data *data);
long update_download_github(update_data *data);
long update_download_aminet(update_data *data);
long update_unpack(update_data *data);

#endif /* _UPDATECHECK_H */
