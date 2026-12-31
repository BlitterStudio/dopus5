/*

Directory Opus 5
Copyright 2026 Dimitris Panokostas

This program is free software; you can redistribute it and/or
modify it under the terms of the AROS Public License version 1.1.

*/

// A small HTTP and HTTPS client: HTTP/1.0 GET requests, so that answers are not
// chunked. Certificates are always checked. The user's abort and a TCP/IP stack's break
// signal are the same Ctrl-C, sent by the progress window.

#include "updatecheck.h"

#define __NOLIBBASE__
#define __NOGLOBALIFACE__
#include <proto/socket.h>
#undef __NOGLOBALIFACE__
#undef __NOLIBBASE__
#include <netinet/in.h>
#include <netdb.h>
#include <sys/time.h>
#ifdef __MORPHOS__
	#include <amitcp/socketbasetags.h>
#endif

#ifdef UPDATE_HAVE_TLS
	#ifndef __MORPHOS__
		#include <proto/amissl.h>
	#endif
	#include <openssl/evp.h>
#endif

#define UPDATE_TIMEOUT 60
#define UPDATE_MAX_REDIRECTS 5
#define UPDATE_MAX_TEXT (1024 * 1024)

// The module runs in one process at a time (Opus starts it as an exclusive one),
// so one base is enough. ftp_tls.c uses it too.
struct Library *SocketBase = NULL;
#ifdef __amigaos4__
struct SocketIFace *ISocket = NULL;
#endif

typedef long (*update_sink)(update_data *data, const char *buf, long len);

long update_net_open(update_data *data)
{
	struct TagItem tags[2];

	data->socket = -1;

	if (!(SocketBase = OpenLibrary("bsdsocket.library", 3)))
		return MSG_NO_TCPIP;
#ifdef __amigaos4__
	if (!(ISocket = (struct SocketIFace *)GetInterface(SocketBase, "main", 1, NULL)))
	{
		CloseLibrary(SocketBase);
		SocketBase = NULL;
		return MSG_NO_TCPIP;
	}
#endif

	// Let a message to our process, such as the one to quit when Opus does, end a blocking
	// call too: name lookups, connecting and the TLS handshake wait inside the stack
	tags[0].ti_Tag = SBTM_SETVAL(SBTC_BREAKMASK);
	tags[0].ti_Data = SIGBREAKF_CTRL_C | (1 << data->ipc->command_port->mp_SigBit);
	tags[1].ti_Tag = TAG_END;
	SocketBaseTagList(tags);

	return 0;
}

void update_net_close(update_data *data)
{
	if (!SocketBase)
		return;

#ifdef __amigaos4__
	DropInterface((struct Interface *)ISocket);
	ISocket = NULL;
#endif
	CloseLibrary(SocketBase);
	SocketBase = NULL;
}

static void update_disconnect(update_data *data)
{
#ifdef UPDATE_HAVE_TLS
	if (data->secure)
		ftp_tls_session_cleanup(&data->tls);
#endif
	if (data->socket >= 0)
		CloseSocket(data->socket);
	data->socket = -1;
}

static long update_connect_socket(update_data *data, char *host)
{
	struct hostent *he;
	struct sockaddr_in addr;

	// A signal left over from an earlier message would break the first call
	SetSignal(0, 1 << data->ipc->command_port->mp_SigBit);
	if (update_check_abort(data))
		return UPDATE_ABORTED;

	if (!(he = (struct hostent *)gethostbyname((APTR)host)) || he->h_addrtype != AF_INET)
		return MSG_NO_CONNECTION;

	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(data->secure ? 443 : 80);
	memcpy(&addr.sin_addr, he->h_addr_list[0], sizeof(addr.sin_addr));

	if ((data->socket = socket(AF_INET, SOCK_STREAM, 0)) < 0 ||
		connect(data->socket, (struct sockaddr *)&addr, sizeof(addr)) < 0)
		return MSG_NO_CONNECTION;

	return 0;
}

static long update_connect(update_data *data, char *host)
{
	long error;

	if ((error = update_connect_socket(data, host)))
		return error;

#ifdef UPDATE_HAVE_TLS
	if (data->secure)
	{
		// GitHub hangs up if the handshake takes more than about ten seconds, so ask for
		// the certificate that is quicker to check first
		if (ftp_tls_connect_rsa(&data->tls, data->socket, host))
			return 0;

		// It may stop having one
		if (ftp_tls_session_error(&data->tls) == FTP_TLS_ERROR_HANDSHAKE)
		{
			update_disconnect(data);
			if (update_check_abort(data))
				return UPDATE_ABORTED;
			if ((error = update_connect_socket(data, host)))
				return error;
			if (ftp_tls_connect(&data->tls, data->socket, host, TRUE))
				return 0;
		}

		switch (ftp_tls_session_error(&data->tls))
		{
		case FTP_TLS_ERROR_VERIFY_PATHS:
		case FTP_TLS_ERROR_VERIFY_RESULT:
			return MSG_BAD_CERTIFICATE;
		}
		return MSG_NO_CONNECTION;
	}
#endif

	return 0;
}

static long update_send(update_data *data, char *buf, long size)
{
#ifdef UPDATE_HAVE_TLS
	if (data->secure)
		return ftp_tls_write(&data->tls, buf, size);
#endif
	return send(data->socket, (APTR)buf, size, 0);
}

static long update_receive(update_data *data, char *buf, long size)
{
#ifdef UPDATE_HAVE_TLS
	if (data->secure)
		return ftp_tls_read(&data->tls, buf, size);
#endif
	return recv(data->socket, (APTR)buf, size, 0);
}

// Is there data that waiting for the socket would not show?
static BOOL update_pending(update_data *data)
{
#ifdef UPDATE_HAVE_TLS
	if (data->secure)
		return ftp_tls_pending(&data->tls) > 0;
#endif
	return FALSE;
}

// Read what has arrived; 0 at the end of the connection, -1 on abort or if nothing comes
static long update_read(update_data *data, char *buf, long size)
{
	long got;

	while (!update_pending(data))
	{
		ULONG signals = SIGBREAKF_CTRL_C | (1 << data->ipc->command_port->mp_SigBit);
		struct timeval timeout;
		fd_set fds;

		FD_ZERO(&fds);
		FD_SET(data->socket, &fds);
		timeout.tv_sec = UPDATE_TIMEOUT;
		timeout.tv_usec = 0;

		got = WaitSelect(data->socket + 1, &fds, NULL, NULL, &timeout, &signals);

		// The abort flag may be set only after the signal
		if (got <= 0 && (signals & SIGBREAKF_CTRL_C))
			data->aborted = TRUE;
		if (update_check_abort(data))
			return -1;
		if (got > 0)
			break;

		// A signal left over from an earlier message ends the wait too
		if (got < 0 || !signals)
			return -1;
	}

	// Servers may close without a TLS close message. The callers notice missing data.
	got = update_receive(data, buf, size);
	return (got > 0) ? got : 0;
}

// Send a request for data->url and read the headers of the answer
static long update_request(update_data *data)
{
	char host[128], *end;
	const char *path;
	long error, len;

	data->http_status = 0;

	if (!update_split_url(data->url, data->secure ? "https://" : "http://", host, sizeof(host), &path))
		return MSG_BAD_ANSWER;
	if ((error = update_connect(data, host)))
		return error;

	len = snprintf(data->headers,
				   sizeof(data->headers),
				   "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: DirectoryOpus/%lu.%lu\r\nConnection: close\r\n\r\n",
				   path,
				   host,
				   (unsigned long)data->version,
				   (unsigned long)data->revision);
	if (update_send(data, data->headers, len) != len)
		return MSG_CONNECTION_LOST;

	for (len = 0;;)
	{
		long got = update_read(data, data->headers + len, sizeof(data->headers) - 1 - len);

		if (got <= 0)
			return MSG_CONNECTION_LOST;

		len += got;
		data->headers[len] = 0;
		if ((end = strstr(data->headers, "\r\n\r\n")))
			break;
		if (len == sizeof(data->headers) - 1)
			return MSG_BAD_ANSWER;
	}

	// End the headers after their last line
	data->body = end + 4;
	data->body_size = len - (data->body - data->headers);
	end[2] = 0;
	data->http_status = update_http_status(data->headers);
	return 0;
}

// Pass the body of the answer on
static long update_body(update_data *data, update_sink sink)
{
	char value[16];
	unsigned long length = 0, done = data->body_size;
	BOOL known;
	long error, got;

	// GitHub's API leaves the length out of generated answers
	if ((known = update_http_header(data->headers, "Content-Length", value, sizeof(value))) &&
		!update_parse_number(value, &length))
		return MSG_BAD_ANSWER;

	// Aminet tells the size of the archive only here
	if (data->file && known && !data->release.size)
	{
		data->release.size = length;
		SetProgressWindowTags(data->progress, PW_FileSize, length, TAG_END);
	}

	if (data->body_size && (error = sink(data, data->body, data->body_size)))
		return error;

	while (!known || done < length)
	{
		if ((got = update_read(data, data->buffer, sizeof(data->buffer))) <= 0)
		{
			if (got == 0 && !known)
				break;
			return MSG_CONNECTION_LOST;
		}
		if ((error = sink(data, data->buffer, got)))
			return error;
		done += got;
	}

	return 0;
}

// Get a file, following redirections. They cannot lead from https to http.
static long update_get(update_data *data, const char *url, update_sink sink)
{
	short redirects;

	stccpy(data->url, url, sizeof(data->url));
	data->secure = !strncmp(url, "https:", 6);

	for (redirects = 0; redirects <= UPDATE_MAX_REDIRECTS; redirects++)
	{
		BOOL redirected = FALSE;
		long error;

		if (!(error = update_request(data)))
		{
			switch (data->http_status)
			{
			case 200:
				error = update_body(data, sink);
				break;

			case 301:
			case 302:
			case 303:
			case 307:
			case 308:
				redirected = update_http_header(data->headers, "Location", data->url, sizeof(data->url));
				// fall through

			default:
				error = MSG_BAD_ANSWER;
				break;
			}
		}

		update_disconnect(data);
		if (update_check_abort(data))
			return UPDATE_ABORTED;
		if (!redirected)
			return error;
	}

	return MSG_BAD_ANSWER;
}

// Collect the answer as text
static long update_text_sink(update_data *data, const char *buf, long len)
{
	ULONG used = (data->text) ? strlen(data->text) : 0;

	if (used + len >= data->text_size)
	{
		ULONG size = (data->text_size) ? data->text_size * 2 : 32768;
		char *text;

		while (size <= used + len)
			size *= 2;
		if (size > UPDATE_MAX_TEXT)
			return MSG_BAD_ANSWER;
		if (!(text = AllocVec(size, 0)))
			return MSG_NO_MEMORY;
		if (data->text)
			CopyMem(data->text, text, used);
		FreeVec(data->text);
		data->text = text;
		data->text_size = size;
	}

	CopyMem((APTR)buf, data->text + used, len);
	data->text[used + len] = 0;
	return 0;
}

static void update_free_text(update_data *data)
{
	FreeVec(data->text);
	data->text = NULL;
	data->text_size = 0;
}

// Get the version of the latest release from Aminet
long update_get_version(update_data *data)
{
	long error;

	if (!(error = update_get(data, UPDATE_AMINET_URL ".readme", update_text_sink)) &&
		(!data->text || !update_parse_readme(data->text, &data->release)))
		error = MSG_BAD_ANSWER;

	update_free_text(data);
	return error;
}

#ifndef UPDATE_BY_HAND

// Write the answer to a file
static long update_file_sink(update_data *data, const char *buf, long len)
{
	if (len > data->release.size - data->file_done)
		return MSG_BAD_CHECKSUM;
	if (Write(data->file, (APTR)buf, len) != len)
		return MSG_WRITE_ERROR;
#ifdef UPDATE_HAVE_TLS
	if (data->digest && !EVP_DigestUpdate((EVP_MD_CTX *)data->digest, buf, len))
		return MSG_BAD_CHECKSUM;
#endif

	data->file_done += len;
	SetProgressWindowTags(data->progress, PW_FileNum, 1, PW_FileDone, data->file_done, TAG_END);
	return 0;
}

// Download to data->archive; the caller checks the contents
static long update_download(update_data *data, const char *url)
{
	long error;

	if (!(data->file = Open(data->archive, MODE_NEWFILE)))
		return MSG_WRITE_ERROR;

	data->file_done = 0;
	if (!(error = update_get(data, url, update_file_sink)) && data->file_done != data->release.size)
		error = MSG_BAD_CHECKSUM;

	// Buffered writes can still fail here
	if (!Close(data->file) && !error)
		error = MSG_WRITE_ERROR;
	data->file = 0;
	if (error)
		DeleteFile(data->archive);
	return error;
}

// Download the archive from Aminet. Only its size can be checked.
long update_download_aminet(update_data *data)
{
	return update_download(data, UPDATE_AMINET_URL ".lha");
}

#endif /* !UPDATE_BY_HAND */

#ifdef UPDATE_HAVE_TLS

// Needed for the connections to GitHub and the checksum
BOOL update_tls_open(update_data *data)
{
	ftp_tls_session_init(&data->tls);
	return ftp_tls_backend_acquire() ? TRUE : FALSE;
}

void update_tls_close(update_data *data)
{
	ftp_tls_backend_release();
}

// Get the archive of the latest release from GitHub
long update_get_release(update_data *data)
{
	long error;

	if (!(error = update_get(data, UPDATE_RELEASE_URL, update_text_sink)) &&
		(!data->text || !update_parse_release(data->text, UPDATE_TARGET, &data->release)))
		error = MSG_BAD_ANSWER;

	update_free_text(data);
	return error;
}

// Download the archive from GitHub and compare its checksum
long update_download_github(update_data *data)
{
	unsigned char digest[EVP_MAX_MD_SIZE];
	long error;

	if (!(data->digest = EVP_MD_CTX_new()))
		return MSG_NO_MEMORY;

	if (!EVP_DigestInit_ex((EVP_MD_CTX *)data->digest, EVP_sha256(), NULL))
		error = MSG_BAD_CHECKSUM;
	else if (!(error = update_download(data, data->release.url)) &&
			 (!EVP_DigestFinal_ex((EVP_MD_CTX *)data->digest, digest, NULL) ||
			  memcmp(digest, data->release.digest, sizeof(data->release.digest))))
	{
		DeleteFile(data->archive);
		error = MSG_BAD_CHECKSUM;
	}

	EVP_MD_CTX_free((EVP_MD_CTX *)data->digest);
	data->digest = 0;
	return error;
}

#endif /* UPDATE_HAVE_TLS */
