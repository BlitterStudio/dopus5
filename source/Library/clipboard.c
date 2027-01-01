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

#include "dopuslib.h"
#include "clipboard.h"

ClipHandle *LIBFUNC L_OpenClipBoard(REG(d0, ULONG unit))
{
	ClipHandle *clip;

	// Allocate handle
	if (!(clip = AllocVec(sizeof(ClipHandle), MEMF_CLEAR)))
		return 0;

	// Open clipboard
	if (!(clip->clip_Port = CreateMsgPort()) ||
		!(clip->clip_Req = (struct IOClipReq *)CreateIORequest(clip->clip_Port, sizeof(struct IOClipReq))) ||
		(OpenDevice("clipboard.device", unit, (struct IORequest *)clip->clip_Req, 0)))
	{
		L_CloseClipBoard(clip);
		return 0;
	}

	return clip;
}

void LIBFUNC L_CloseClipBoard(REG(a0, ClipHandle *clip))
{
	if (clip)
	{
		// Got clip request?
		if (clip->clip_Req)
		{
			// Device open?
			if (clip->clip_Req->io_Device)
			{
				// Written to?
				if (clip->clip_Write)
				{
					// Update it
					clip->clip_Req->io_Command = CMD_UPDATE;
					DoIO((struct IORequest *)clip->clip_Req);
				}

				// Close it
				CloseDevice((struct IORequest *)clip->clip_Req);
			}

			// Delete request
			DeleteIORequest((struct IORequest *)clip->clip_Req);
		}

		// Delete port
		DeleteMsgPort(clip->clip_Port);

		// Free clip handle
		FreeVec(clip);
	}
}

BOOL LIBFUNC L_WriteClipString(REG(a0, ClipHandle *clip), REG(a1, char *string), REG(d0, long length))
{
	char pad = 0;
	ULONG padding;
	struct IOClipReq *req;

	if (!clip || !string || length < -1)
		return FALSE;

	if (length == -1)
		length = strlen(string);
	if ((unsigned long)length > 0xffffffffUL - 4 * sizeof(ULONG))
		return FALSE;
	padding = length & 1;

	clip->clip_Header[0] = ID_FORM;
	clip->clip_Header[1] = 3 * sizeof(ULONG) + length + padding;
	clip->clip_Header[2] = ID_FTXT;
	clip->clip_Header[3] = ID_CHRS;
	clip->clip_Header[4] = length;
#ifdef __AROS__
	for (int i = 0; i < 5; i++)
		clip->clip_Header[i] = AROS_LONG2BE(clip->clip_Header[i]);
#endif

	// A write holds the clipboard unit until CMD_UPDATE: from the first one on,
	// L_CloseClipBoard() has to send it, whatever happens to the rest
	clip->clip_Write = 1;
	req = clip->clip_Req;
	req->io_Data = (APTR)clip->clip_Header;
	req->io_Length = sizeof(clip->clip_Header);
	req->io_Offset = 0;
	req->io_Command = CMD_WRITE;
	if (DoIO((struct IORequest *)req) || req->io_Actual != req->io_Length)
		return FALSE;

	if (length)
	{
		req->io_Data = string;
		req->io_Length = length;
		if (DoIO((struct IORequest *)req) || req->io_Actual != req->io_Length)
			return FALSE;
	}

	if (padding)
	{
		req->io_Data = &pad;
		req->io_Length = 1;
		if (DoIO((struct IORequest *)req) || req->io_Actual != req->io_Length)
			return FALSE;
	}

	return TRUE;
}

long LIBFUNC L_ReadClipString(REG(a0, ClipHandle *clip), REG(a1, char *string), REG(d0, long length))
{
	struct IOClipReq *req;
	long len = 0;

	if (!clip || !string || length < 1)
		return 0;

	req = clip->clip_Req;
	req->io_Data = (APTR)clip->clip_Header;
	req->io_Length = sizeof(clip->clip_Header);
	req->io_Offset = 0;
	req->io_Command = CMD_READ;
	if (DoIO((struct IORequest *)req))
		return 0;

	if (req->io_Actual == sizeof(clip->clip_Header))
	{
#ifdef __AROS__
		// Accept clips written by older DOpus versions in native byte order.
		if (clip->clip_Header[0] != ID_FORM)
			for (int i = 0; i < 5; i++)
				clip->clip_Header[i] = AROS_BE2LONG(clip->clip_Header[i]);
#endif
		if (clip->clip_Header[0] == ID_FORM && clip->clip_Header[2] == ID_FTXT && clip->clip_Header[3] == ID_CHRS)
		{
			req->io_Length = clip->clip_Header[4];
			if (req->io_Length >= (unsigned long)length)
				req->io_Length = length - 1;
			if (req->io_Length)
			{
				req->io_Data = string;
				if (!DoIO((struct IORequest *)req))
					len = req->io_Actual;
			}
			string[len] = 0;
		}
	}

	// Drain the read so clipboard.device releases this reader.
	req->io_Data = clip->clip_Buffer;
	req->io_Length = sizeof(clip->clip_Buffer);
	while (req->io_Actual)
	{
		if (DoIO((struct IORequest *)req))
			break;
	}

	return len;
}
