/*
 * Host unit tests for IFF files written with IFF_SAFE.
 * Links the real iff.c and buffered_io.c to a small file system in memory.
 *
 * Compile and run with: make -C source/Library -f tests/makefile.tests test
 */

#include "dopuslib.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>

#define ID_TEST 0x54455354UL
#define ID_DATA 0x44415441UL

#define FILE_NAME "T:position-info"
#define MAX_FILES 8
#define MAX_SIZE 16384
#define DIR_LOCK ((BPTR)0x1000)

void *DOSBase = NULL;

typedef struct
{
	char name[64];
	char data[MAX_SIZE];
	LONG size;
	LONG position;
	LONG protection;
	BOOL exists;
} MockFile;

static MockFile files[MAX_FILES];
static LONG disk_free;	// Bytes that Write() still takes
static LONG io_error;
static int fail_open;
static int fail_seek;
static int fail_buffer;
static int lock_count;
static int open_count;

/* -------------------------------------------------------------------------- */
/* DOS                                                                        */
/* -------------------------------------------------------------------------- */

static MockFile *find_file(const char *name)
{
	int i;

	for (i = 0; i < MAX_FILES; i++)
	{
		if (files[i].exists && strcmp(files[i].name, name) == 0)
			return &files[i];
	}
	io_error = ERROR_OBJECT_NOT_FOUND;
	return NULL;
}

static MockFile *new_file(const char *name)
{
	int i;

	for (i = 0; i < MAX_FILES && files[i].exists; i++)
		;
	assert(i < MAX_FILES);
	assert(strlen(name) < sizeof(files[i].name));
	memset(&files[i], 0, sizeof(files[i]));
	strcpy(files[i].name, name);
	files[i].exists = 1;
	return &files[i];
}

BPTR Lock(const char *name, LONG type)
{
	MockFile *file = find_file(name);

	(void)type;
	if (file)
		lock_count++;
	return (BPTR)file;
}

BOOL UnLock(BPTR lock)
{
	if (lock)
		lock_count--;
	return 1;
}

BPTR ParentDir(BPTR lock)
{
	assert(lock && lock != DIR_LOCK);
	lock_count++;
	return DIR_LOCK;
}

BOOL NameFromLock(BPTR lock, char *buffer, LONG length)
{
	assert(lock == DIR_LOCK && length > 2);
	strcpy(buffer, "T:");
	return 1;
}

BOOL AddPart(char *dirname, const char *filename, ULONG size)
{
	assert(strlen(dirname) + strlen(filename) < size);
	strcat(dirname, filename);
	return 1;
}

BOOL Examine(BPTR lock, struct FileInfoBlock *fib)
{
	memset(fib, 0, sizeof(*fib));
	fib->fib_Protection = ((MockFile *)lock)->protection;
	return 1;
}

BOOL ExamineFH(BPTR fh, struct FileInfoBlock *fib)
{
	return Examine(fh, fib);
}

BOOL Rename(const char *from, const char *to)
{
	MockFile *file = find_file(from);

	if (!file)
		return 0;
	if (find_file(to))
	{
		io_error = ERROR_OBJECT_EXISTS;
		return 0;
	}
	strcpy(file->name, to);
	return 1;
}

BOOL DeleteFile(const char *name)
{
	MockFile *file = find_file(name);

	if (!file)
		return 0;
	file->exists = 0;
	return 1;
}

BOOL SetProtection(const char *name, LONG mask)
{
	MockFile *file = find_file(name);

	if (!file)
		return 0;
	file->protection = mask;
	return 1;
}

BPTR Open(const char *name, LONG accessMode)
{
	MockFile *file = NULL;

	if (accessMode == MODE_OLDFILE)
		file = find_file(name);
	else if (fail_open)
		io_error = ERROR_OBJECT_IN_USE;
	else
	{
		DeleteFile(name);
		file = new_file(name);
	}
	if (file)
	{
		file->position = 0;
		open_count++;
	}
	return (BPTR)file;
}

LONG Close(BPTR file)
{
	assert(file);
	open_count--;
	return 1;
}

LONG Read(BPTR fh, APTR buffer, LONG length)
{
	MockFile *file = (MockFile *)fh;

	if (length > file->size - file->position)
		length = file->size - file->position;
	memcpy(buffer, file->data + file->position, length);
	file->position += length;
	return length;
}

/* New data needs room on the disk, data written over old data does not */
LONG Write(BPTR fh, APTR buffer, LONG length)
{
	MockFile *file = (MockFile *)fh;
	LONG room = file->size - file->position + disk_free;

	assert(file->position + length <= MAX_SIZE);
	if (length > room)
	{
		length = room;
		io_error = ERROR_DISK_FULL;
	}
	memcpy(file->data + file->position, buffer, length);
	file->position += length;
	if (file->position > file->size)
	{
		disk_free -= file->position - file->size;
		file->size = file->position;
	}
	return length;
}

LONG Seek(BPTR fh, LONG position, LONG mode)
{
	MockFile *file = (MockFile *)fh;
	LONG old_position = file->position;

	if (mode == OFFSET_CURRENT)
		position += old_position;
	else if (mode == OFFSET_END)
		position += file->size;
	if (fail_seek || position < 0 || position > file->size)
		return -1;
	file->position = position;
	return old_position;
}

LONG IoErr(void)
{
	return io_error;
}

LONG SetIoErr(LONG result)
{
	LONG old = io_error;

	io_error = result;
	return old;
}

/* -------------------------------------------------------------------------- */
/* Exec and the Library functions that iff.c uses                             */
/* -------------------------------------------------------------------------- */

APTR AllocVec(ULONG byteSize, ULONG attributes)
{
	if (fail_buffer && byteSize == 4096)
		return NULL;
	return (attributes & MEMF_CLEAR) ? calloc(1, byteSize) : malloc(byteSize);
}

void FreeVec(APTR memoryBlock)
{
	free(memoryBlock);
}

APTR FindTask(const char *name)
{
	(void)name;
	return (APTR)0x2000;
}

void CopyMem(const void *source, APTR dest, ULONG size)
{
	memcpy(dest, source, size);
}

void NewList(struct List *list)
{
	list->lh_Head = (struct Node *)&list->lh_Tail;
	list->lh_Tail = NULL;
	list->lh_TailPred = (struct Node *)&list->lh_Head;
}

void AddTail(struct List *list, struct Node *node)
{
	node->ln_Succ = (struct Node *)&list->lh_Tail;
	node->ln_Pred = list->lh_TailPred;
	list->lh_TailPred->ln_Succ = node;
	list->lh_TailPred = node;
}

void lsprintf(char *buf, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsprintf(buf, fmt, ap);
	va_end(ap);
}

typedef struct MemBlock
{
	struct MemBlock *next;
	uint64_t data[1];
} MemBlock;

APTR L_NewMemHandle(ULONG puddle_size, ULONG thresh_size, ULONG type)
{
	(void)puddle_size;
	(void)thresh_size;
	(void)type;
	return calloc(1, sizeof(MemBlock));
}

APTR L_AllocMemH(APTR handle, ULONG size)
{
	MemBlock *block = calloc(1, sizeof(MemBlock) + size);

	if (!block)
		return NULL;
	block->next = ((MemBlock *)handle)->next;
	((MemBlock *)handle)->next = block;
	return block->data;
}

void L_ClearMemHandle(APTR handle)
{
	MemBlock *block = ((MemBlock *)handle)->next;

	while (block)
	{
		MemBlock *next = block->next;

		free(block);
		block = next;
	}
	((MemBlock *)handle)->next = NULL;
}

void L_FreeMemHandle(APTR handle)
{
	L_ClearMemHandle(handle);
	free(handle);
}

/* The tests do not use the clipboard */
struct MsgPort *CreateMsgPort(void)
{
	return NULL;
}

void DeleteMsgPort(struct MsgPort *port)
{
	(void)port;
}

struct IORequest *CreateIORequest(struct MsgPort *port, ULONG size)
{
	(void)port;
	(void)size;
	return NULL;
}

void DeleteIORequest(struct IORequest *request)
{
	(void)request;
}

BYTE OpenDevice(const char *name, IPTR unit, struct IORequest *request, ULONG flags)
{
	(void)name;
	(void)unit;
	(void)request;
	(void)flags;
	return -1;
}

void CloseDevice(struct IORequest *request)
{
	(void)request;
}

BYTE DoIO(struct IORequest *request)
{
	(void)request;
	return -1;
}

/* -------------------------------------------------------------------------- */
/* Tests                                                                      */
/* -------------------------------------------------------------------------- */

static int save(char fill, ULONG size)
{
	char data[MAX_SIZE / 2];
	IFFHandle *iff;

	memset(data, fill, sizeof(data));
	if (!(iff = L_IFFOpen(FILE_NAME, IFF_WRITE | IFF_SAFE, ID_TEST)))
		return 0;
	/* Like most callers, do not report a failure with IFFFailure() */
	(void)L_IFFWriteChunk(iff, data, ID_DATA, size);
	L_IFFClose(iff);
	return 1;
}

/* The file is a complete FORM with one chunk of the given contents, and no
 * other file, lock or file handle is left */
static void check_file(char fill, long size)
{
	char data[MAX_SIZE / 2];
	IFFHandle *iff;
	MockFile *file = find_file(FILE_NAME);
	ULONG form_size;
	int i, count = 0;

	assert(file);
	memcpy(&form_size, file->data + sizeof(ULONG), sizeof(ULONG));
	assert(form_size == (ULONG)file->size - 2 * sizeof(ULONG));

	assert((iff = L_IFFOpen(FILE_NAME, IFF_READ, ID_TEST)));
	assert(L_IFFNextChunk(iff, 0) == ID_DATA);
	assert(L_IFFChunkSize(iff) == size);
	assert(L_IFFReadChunkBytes(iff, data, size) == size);
	for (i = 0; i < size; i++)
		assert(data[i] == fill);
	L_IFFClose(iff);

	for (i = 0; i < MAX_FILES; i++)
		count += files[i].exists;
	assert(count == 1);
	assert(lock_count == 0);
	assert(open_count == 0);
}

/* A disk with a file saved earlier */
static void start(void)
{
	memset(files, 0, sizeof(files));
	io_error = 0;
	fail_open = fail_seek = fail_buffer = 0;
	disk_free = 4 * MAX_SIZE;
	assert(save('a', 100));
	check_file('a', 100);
}

static void test_new_file_replaces_the_old_one(void)
{
	start();
	assert(save('b', 200));
	check_file('b', 200);
	assert(save('c', 6000));
	check_file('c', 6000);
}

static void test_open_failure_keeps_the_old_file(void)
{
	start();
	fail_open = 1;
	assert(!save('b', 200));
	assert(IoErr() == ERROR_OBJECT_IN_USE);
	check_file('a', 100);
}

static void test_header_failure_keeps_the_old_file(void)
{
	start();
	fail_buffer = 1;
	disk_free = 8;
	assert(!save('b', 200));
	assert(IoErr() == ERROR_DISK_FULL);
	check_file('a', 100);
}

/* All data fits in the buffer, so the disk is full only when the file closes */
static void test_full_disk_at_close_keeps_the_old_file(void)
{
	LONG room;

	for (room = 0; room < 220; room++)
	{
		start();
		disk_free = room;
		save('b', 200);
		check_file('a', 100);
	}

	start();
	disk_free = room;
	assert(save('b', 200));
	check_file('b', 200);
}

static void test_full_disk_in_a_chunk_keeps_the_old_file(void)
{
	start();
	disk_free = 5000;
	save('b', 6000);
	check_file('a', 100);
}

static void test_missing_size_keeps_the_old_file(void)
{
	start();
	fail_seek = 1;
	save('b', 200);
	fail_seek = 0;
	check_file('a', 100);
}

static void test_caller_failure_keeps_the_old_file(void)
{
	IFFHandle *iff;

	start();
	assert((iff = L_IFFOpen(FILE_NAME, IFF_WRITE | IFF_SAFE, ID_TEST)));
	L_IFFFailure(iff);
	L_IFFClose(iff);
	check_file('a', 100);
}

static void test_read_only_file_stays(void)
{
	start();
	find_file(FILE_NAME)->protection = FIBF_DELETE;
	assert(!save('b', 200));
	check_file('a', 100);
}

int main(void)
{
	test_new_file_replaces_the_old_one();
	test_open_failure_keeps_the_old_file();
	test_header_failure_keeps_the_old_file();
	test_full_disk_at_close_keeps_the_old_file();
	test_full_disk_in_a_chunk_keeps_the_old_file();
	test_missing_size_keeps_the_old_file();
	test_caller_failure_keeps_the_old_file();
	test_read_only_file_stays();
	printf("ALL SAFE IFF TESTS PASSED\n");
	return 0;
}
