#ifndef _DOPUSLIB_H
#define _DOPUSLIB_H

/*
 * Minimal host shim for compiling real Library C units (strings.c, 64bit.c,
 * buffered_io.c) under host gcc/clang with ASan/UBSan.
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

#endif /* _DOPUSLIB_H */
