#ifndef _DOPUSLIB_H
#define _DOPUSLIB_H

/*
 * Minimal host shim for compiling real Library C units (strings.c, 64bit.c,
 * buffered_io.c, iff.c) under host gcc/clang with ASan/UBSan.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define LIBFUNC
#define REG(reg, decl) decl

typedef int32_t BOOL;
typedef int32_t LONG;
typedef uint32_t ULONG;
typedef uint16_t UWORD;
typedef uint8_t UBYTE;
typedef uint64_t UQUAD;
typedef int64_t QUAD;
typedef char *STRPTR;
typedef void *APTR;
typedef uintptr_t BPTR;

#define MEMF_CLEAR (1UL << 16)
#define OFFSET_BEGINNING -1
#define OFFSET_CURRENT 0
#define OFFSET_END 1

struct DateStamp
{
	LONG ds_Days;
	LONG ds_Minute;
	LONG ds_Tick;
};

struct FileInfoBlock
{
	LONG fib_DiskKey;
	LONG fib_DirEntryType;
	char fib_FileName[108];
	LONG fib_Protection;
	LONG fib_EntryType;
	LONG fib_Size;
	LONG fib_NumBlocks;
	struct DateStamp fib_Date;
	char fib_Comment[80];
	UWORD fib_OwnerUID;
	UWORD fib_OwnerGID;
	char fib_Reserved[32];
};

/* Mirrors source/Library/dopuslib.h:66-81 where fib_Size64 overlays fib_EntryType/fib_Size */
typedef struct FileInfoBlock64_s
{
	LONG fib_DiskKey;
	LONG fib_DirEntryType;
	char fib_FileName[108];
	LONG fib_Protection;
	UQUAD fib_Size64;
	LONG fib_NumBlocks;
	struct DateStamp fib_Date;
	char fib_Comment[80];
	UWORD fib_OwnerUID;
	UWORD fib_OwnerGID;
	char fib_Reserved[32];
} FileInfoBlock64;

struct AnchorPath
{
	struct FileInfoBlock ap_Info;
};

extern char decimal_point;
extern void *DOSBase;

int stccpy(char *p, const char *q, int n);
void lsprintf(char *buf, const char *fmt, ...);

/* Mocked Exec / DOS entry points used by 64bit.c and buffered_io.c */
APTR AllocVec(ULONG byteSize, ULONG attributes);
void FreeVec(APTR memoryBlock);
BPTR Open(const char *name, LONG accessMode);
LONG Close(BPTR file);
LONG Read(BPTR file, APTR buffer, LONG length);
LONG Write(BPTR file, APTR buffer, LONG length);
LONG Seek(BPTR file, LONG position, LONG offset);
BOOL Examine(BPTR lock, struct FileInfoBlock *fib);
BOOL ExNext(BPTR lock, struct FileInfoBlock *fib);
BOOL ExamineFH(BPTR fh, struct FileInfoBlock *fib);
LONG MatchFirst(STRPTR pat, struct AnchorPath *anchor);
LONG MatchNext(struct AnchorPath *anchor);

/* Library functions under test */
BOOL L_StrCombine(char *buf, char *one, char *two, int lim);
BOOL L_StrConcat(char *buf, char *cat, int lim);
ULONG L_Atoh(unsigned char *buf, short len);

void L_DivideU64(UQUAD *num, ULONG div, UQUAD *rem, UQUAD *quo);
void L_ItoaU64(UQUAD *num, char *str, int str_size, char sep);
void L_DivideToString64(char *string, int str_size, UQUAD *bytes, ULONG div, int places, char sep);
void L_BytesToString64(UQUAD *bytes, char *string, int str_size, int places, char sep);
BOOL L_ExamineLock64(BPTR lock, FileInfoBlock64 *fib);
BOOL L_ExamineNext64(BPTR lock, FileInfoBlock64 *fib);
BOOL L_ExamineHandle64(BPTR fh, FileInfoBlock64 *fib);
LONG L_MatchFirst64(STRPTR pat, struct AnchorPath *panchor);
LONG L_MatchNext64(struct AnchorPath *panchor);

APTR L_OpenBuf(char *name, long mode, long buffer_size);
long L_CloseBuf(APTR file);
long L_ReadBuf(APTR file, char *data, long size);
long L_WriteBuf(APTR file, const char *data, long size);
long L_FlushBuf(APTR file);
long L_SeekBuf(APTR file, long offset, long mode);
long L_ExamineBuf(APTR file, struct FileInfoBlock *fib);
BPTR L_FHFromBuf(APTR file);
long L_ReadBufLine(APTR file, char *data, long size);

/* Exec, DOS and clipboard parts used by iff.c */
typedef uintptr_t IPTR;
typedef int8_t BYTE;

#define REGARGS
#define FOREVER for (;;)
#define MEMF_ANY 0
#define MODE_OLDFILE 1005
#define MODE_NEWFILE 1006
#define ACCESS_READ -2
#define FIBF_DELETE (1L << 0)
#define FIBF_EXECUTE (1L << 1)
#define ERROR_OBJECT_IN_USE 202
#define ERROR_OBJECT_EXISTS 203
#define ERROR_OBJECT_NOT_FOUND 205
#define ERROR_OBJECT_WRONG_TYPE 212
#define ERROR_DISK_FULL 221
#define CMD_READ 2
#define CMD_WRITE 3
#define CMD_UPDATE 4
#define ID_FORM 0x464f524dUL

/* As in dopus/common.h and libraries/dopus5.h */
#define D_S(type, name)              \
	char a_##name[sizeof(type) + 3]; \
	type *name = (type *)((IPTR)(a_##name + 3) & ~3);
#define IFF_READ MODE_OLDFILE
#define IFF_WRITE MODE_NEWFILE
#define IFF_CLIP 0x8000
#define IFF_SAFE 0x4000
#define IFF_ASYNC 0x2000

/* Word aligned like the structures that hold them */
#pragma pack(2)
struct Node
{
	struct Node *ln_Succ;
	struct Node *ln_Pred;
};

struct List
{
	struct Node *lh_Head;
	struct Node *lh_Tail;
	struct Node *lh_TailPred;
};

struct MinNode
{
	struct MinNode *mln_Succ;
	struct MinNode *mln_Pred;
};

struct MinList
{
	struct MinNode *mlh_Head;
	struct MinNode *mlh_Tail;
	struct MinNode *mlh_TailPred;
};
#pragma pack()

struct MsgPort;

struct IORequest
{
	int io_Dummy;
};

struct IOClipReq
{
	UWORD io_Command;
	ULONG io_Actual;
	ULONG io_Length;
	APTR io_Data;
	ULONG io_Offset;
};

#include "../../iff.h"

BPTR Lock(const char *name, LONG type);
BOOL UnLock(BPTR lock);
BPTR ParentDir(BPTR lock);
BOOL NameFromLock(BPTR lock, char *buffer, LONG length);
BOOL AddPart(char *dirname, const char *filename, ULONG size);
BOOL Rename(const char *from, const char *to);
BOOL DeleteFile(const char *name);
BOOL SetProtection(const char *name, LONG mask);
LONG IoErr(void);
LONG SetIoErr(LONG result);
APTR FindTask(const char *name);
void CopyMem(const void *source, APTR dest, ULONG size);
void NewList(struct List *list);
void AddTail(struct List *list, struct Node *node);
struct MsgPort *CreateMsgPort(void);
void DeleteMsgPort(struct MsgPort *port);
struct IORequest *CreateIORequest(struct MsgPort *port, ULONG size);
void DeleteIORequest(struct IORequest *request);
BYTE OpenDevice(const char *name, IPTR unit, struct IORequest *request, ULONG flags);
void CloseDevice(struct IORequest *request);
BYTE DoIO(struct IORequest *request);

APTR L_NewMemHandle(ULONG puddle_size, ULONG thresh_size, ULONG type);
APTR L_AllocMemH(APTR handle, ULONG size);
void L_ClearMemHandle(APTR handle);
void L_FreeMemHandle(APTR handle);

IFFHandle *L_IFFOpen(char *name, unsigned short mode, ULONG form);
void L_IFFClose(IFFHandle *handle);
long L_IFFPushChunk(IFFHandle *handle, ULONG id);
long L_IFFWriteChunkBytes(IFFHandle *handle, char *data, long size);
long L_IFFPopChunk(IFFHandle *handle);
long L_IFFWriteChunk(IFFHandle *handle, char *data, ULONG chunk, ULONG size);
unsigned long L_IFFNextChunk(IFFHandle *handle, unsigned long form);
long L_IFFChunkSize(IFFHandle *handle);
long L_IFFReadChunkBytes(IFFHandle *handle, APTR buffer, long size);
void L_IFFFailure(IFFHandle *handle);

#endif /* _DOPUSLIB_H */
