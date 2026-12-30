/*
 * Host unit tests for Library string, 64-bit, buffered I/O, and helper safety.
 * Links real amiga.c (stccpy), strings.c, 64bit.c, and buffered_io.c directly.
 *
 * Compile and run with: make -C source/Library -f tests/makefile.tests test
 */

#include "dopuslib.h"

#include <assert.h>
#include <ctype.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

_Static_assert(offsetof(FileInfoBlock64, fib_Size64) == offsetof(struct FileInfoBlock, fib_EntryType),
			   "fib_Size64 must overlay fib_EntryType/fib_Size");
_Static_assert(offsetof(struct FileInfoBlock, fib_Size) ==
				   offsetof(FileInfoBlock64, fib_Size64) + sizeof(LONG),
			   "fib_Size must lie inside fib_Size64 overlay");
_Static_assert(offsetof(FileInfoBlock64, fib_NumBlocks) == offsetof(struct FileInfoBlock, fib_NumBlocks),
			   "fib_NumBlocks offset must match FileInfoBlock");
_Static_assert(offsetof(FileInfoBlock64, fib_Date) == offsetof(struct FileInfoBlock, fib_Date),
			   "fib_Date offset must match FileInfoBlock");
_Static_assert(offsetof(FileInfoBlock64, fib_Comment) == offsetof(struct FileInfoBlock, fib_Comment),
			   "fib_Comment offset must match FileInfoBlock");
_Static_assert(offsetof(FileInfoBlock64, fib_Reserved) == offsetof(struct FileInfoBlock, fib_Reserved),
			   "fib_Reserved offset must match FileInfoBlock");

#define strnicmp strncasecmp
#define FIBF_GRP_READ    (1L << 12)
#define FIBF_GRP_WRITE   (1L << 11)
#define FIBF_GRP_EXECUTE (1L << 10)
#define FIBF_GRP_DELETE  (1L << 9)
#define FIBF_OTR_READ    (1L << 16)
#define FIBF_OTR_WRITE   (1L << 15)
#define FIBF_OTR_EXECUTE (1L << 14)
#define FIBF_OTR_DELETE  (1L << 13)

char decimal_point = '.';
void *DOSBase = NULL;

/* Test the real stccpy implementation directly */
#include "../amiga.c"

/*
 * Minimal Amiga RawDoFmt-compatible lsprintf shim for 64bit.c:
 * supports literal text, "%%", "%ld", and "%0<width>ld" using 32-bit LONG
 * semantics (matching 64bit.c:130 which passes int to "%ld").
 */
void lsprintf(char *buf, const char *fmt, ...)
{
	va_list ap;
	char *out = buf;
	const char *start = fmt;

	va_start(ap, fmt);
	while (*fmt)
	{
		if (*fmt != '%')
		{
			*out++ = *fmt++;
			continue;
		}
		fmt++;
		if (*fmt == '%')
		{
			*out++ = '%';
			fmt++;
			continue;
		}
		{
			int zero_pad = 0;
			int width = 0;
			if (*fmt == '0')
			{
				zero_pad = 1;
				fmt++;
			}
			while (*fmt >= '0' && *fmt <= '9')
			{
				width = width * 10 + (*fmt - '0');
				fmt++;
			}
			if (*fmt == 'l')
				fmt++;
			assert(*fmt == 'd');
			fmt++;
			if (width == 0 && !zero_pad && fmt >= start + 3 && strncmp(fmt - 3, "%ld", 3) == 0)
			{
				long val = (long)va_arg(ap, int);
				out += snprintf(out, 32, "%ld", val);
			}
			else
			{
				long val = (long)(int32_t)va_arg(ap, unsigned long);
				out += snprintf(out, 32, zero_pad ? "%0*ld" : "%*ld", width, val);
			}
		}
	}
	*out = '\0';
	va_end(ap);
}

/* -------------------------------------------------------------------------- */
/* Mock Exec / DOS hooks for real 64bit.c and buffered_io.c                   */
/* -------------------------------------------------------------------------- */

static int fail_next_alloc = 0;
static int fail_next_alloc_vec = 0;

static void *mock_alloc(size_t sz)
{
	if (fail_next_alloc)
	{
		fail_next_alloc = 0;
		return NULL;
	}
	return calloc(1, sz);
}

APTR AllocVec(ULONG byteSize, ULONG attributes)
{
	if (fail_next_alloc_vec)
	{
		fail_next_alloc_vec = 0;
		return NULL;
	}
	if (attributes & MEMF_CLEAR)
		return calloc(1, byteSize);
	return malloc(byteSize);
}

void FreeVec(APTR memoryBlock)
{
	free(memoryBlock);
}

typedef struct
{
	BOOL open_ok;
	const char *input;
	size_t input_len;
	size_t input_pos;
	LONG read_error;
	LONG short_write_cap;
	LONG write_error;
	LONG seek_error;
	LONG written_len;
	char written[64];
	int close_calls;
	BOOL examine_ok;
	LONG examine_fib_size;
	LONG match_error;
} MockDos;

static MockDos mock_dos;

BPTR Open(const char *name, LONG accessMode)
{
	(void)name;
	(void)accessMode;
	return mock_dos.open_ok ? (BPTR)0x1234 : (BPTR)0;
}

LONG Close(BPTR file)
{
	(void)file;
	mock_dos.close_calls++;
	return 1;
}

LONG Read(BPTR file, APTR buffer, LONG length)
{
	size_t avail, take;

	(void)file;
	if (mock_dos.read_error)
		return -1;
	if (mock_dos.input_pos >= mock_dos.input_len)
		return 0;
	avail = mock_dos.input_len - mock_dos.input_pos;
	take = ((size_t)length < avail) ? (size_t)length : avail;
	memcpy(buffer, mock_dos.input + mock_dos.input_pos, take);
	mock_dos.input_pos += take;
	return (LONG)take;
}

LONG Write(BPTR file, APTR buffer, LONG length)
{
	LONG to_write;

	(void)file;
	if (mock_dos.write_error)
		return -1;
	to_write = (mock_dos.short_write_cap >= 0 && mock_dos.short_write_cap < length)
				   ? mock_dos.short_write_cap
				   : length;
	if (to_write > 0)
	{
		size_t space = sizeof(mock_dos.written) - (size_t)mock_dos.written_len;
		size_t copy = ((size_t)to_write < space) ? (size_t)to_write : space;
		memcpy(mock_dos.written + mock_dos.written_len, buffer, copy);
		mock_dos.written_len += to_write;
	}
	return to_write;
}

LONG Seek(BPTR file, LONG position, LONG mode)
{
	size_t old_pos = mock_dos.input_pos;
	LONG new_pos;

	(void)file;
	if (mock_dos.seek_error)
		return -1;
	if (mode == OFFSET_BEGINNING)
		new_pos = position;
	else if (mode == OFFSET_CURRENT)
		new_pos = (LONG)old_pos + position;
	else
		new_pos = (LONG)mock_dos.input_len + position;
	if (new_pos < 0 || (size_t)new_pos > mock_dos.input_len)
		return -1;
	mock_dos.input_pos = (size_t)new_pos;
	return (LONG)old_pos;
}

BOOL Examine(BPTR lock, struct FileInfoBlock *fib)
{
	(void)lock;
	if (!mock_dos.examine_ok)
		return 0;
	fib->fib_Size = mock_dos.examine_fib_size;
	return 1;
}

BOOL ExNext(BPTR lock, struct FileInfoBlock *fib)
{
	return Examine(lock, fib);
}

BOOL ExamineFH(BPTR fh, struct FileInfoBlock *fib)
{
	return Examine(fh, fib);
}

LONG MatchFirst(STRPTR pat, struct AnchorPath *anchor)
{
	(void)pat;
	if (mock_dos.match_error)
		return mock_dos.match_error;
	anchor->ap_Info.fib_Size = mock_dos.examine_fib_size;
	return 0;
}

LONG MatchNext(struct AnchorPath *anchor)
{
	return MatchFirst(NULL, anchor);
}

/* -------------------------------------------------------------------------- */
/* Remaining local helper models (Program/GUI code not yet host-decoupled)    */
/* -------------------------------------------------------------------------- */

static BOOL strreplace_impl(char *string, const char *old_part, const char *new_part, BOOL path, int buf_size)
{
	short old_part_len;
	char *tempbuf = NULL;

	if (!string || !old_part || !new_part || buf_size <= 0)
		return 0;

	old_part_len = (short)strlen(old_part);
	if (old_part_len == 0)
		return 0;

	if (strnicmp(string, old_part, old_part_len) != 0)
		return 0;

	if (path && string[old_part_len] != 0 && string[old_part_len - 1] != '/' && string[old_part_len - 1] != ':')
		return 0;

	if (strlen(string) > (size_t)old_part_len)
	{
		if (!(tempbuf = mock_alloc(strlen(string + old_part_len) + 1)))
			return 0;
		strcpy(tempbuf, string + old_part_len);
	}

	stccpy(string, new_part, buf_size);
	if (tempbuf)
	{
		L_StrConcat(string, tempbuf, buf_size);
		free(tempbuf);
	}
	return 1;
}

static void final_path_impl(const char *path, char *buf, short buf_size)
{
	const char *ptr, *end_ptr;
	short len;

	if (!buf || buf_size <= 0)
		return;
	if (!path || !*path)
	{
		*buf = 0;
		return;
	}

	end_ptr = path + strlen(path) - 1;
	for (ptr = end_ptr; ptr > path; --ptr)
	{
		if (*ptr == '/')
		{
			if (*(ptr + 1) == 0)
			{
				end_ptr = ptr - 1;
				continue;
			}
			break;
		}
		else if (*ptr == ':')
		{
			if (*(ptr + 1) == 0)
				ptr = path;
			break;
		}
	}
	if (ptr > path)
		++ptr;

	len = (short)(end_ptr - ptr + 1);
	if (len >= buf_size)
		len = buf_size - 1;
	if (len > 0)
		stccpy(buf, ptr, len + 1);
	else
		*buf = 0;
}

static BOOL isdevice_impl(const char *path)
{
	size_t len;
	if (!path || !(len = strlen(path)))
		return 0;
	return path[len - 1] == ':' ? 1 : 0;
}

static long netprot_impl(const char *buf)
{
	static const char keys[] = "rwedrwed";
	static const long bits[8] = {
		FIBF_GRP_READ, FIBF_GRP_WRITE, FIBF_GRP_EXECUTE, FIBF_GRP_DELETE,
		FIBF_OTR_READ, FIBF_OTR_WRITE, FIBF_OTR_EXECUTE, FIBF_OTR_DELETE,
	};
	long protection = 0;
	short a;

	if (!buf)
		return 0;
	for (a = 0; a < 8 && buf[a]; a++)
		if (buf[a] == keys[a])
			protection |= bits[a];
	return protection;
}

static void exchange_words_impl(char *string, int buf_size, int word_start, int word_len, const char *new_word)
{
	char temp_storage[512];
	int str_len;

	if (!string || !new_word || buf_size <= 0 || word_start < 0 || word_len < 0)
		return;
	if (buf_size > 512)
		buf_size = 512;

	str_len = (int)strlen(string);
	if (word_start > str_len)
		word_start = str_len;
	if (word_len > str_len - word_start)
		word_len = str_len - word_start;
	if (word_start >= buf_size)
		word_start = buf_size - 1;

	if (word_start > 0)
		strncpy(temp_storage, string, word_start);
	temp_storage[word_start] = '\0';
	L_StrConcat(temp_storage, (char *)new_word, buf_size);
	L_StrConcat(temp_storage, string + word_start + word_len, buf_size);
	stccpy(string, temp_storage, buf_size);
}

static void secure_insert_paste_impl(char *asterisks, char *real_buf, short max_chars_total, short pos, short old_num, const char *clip)
{
	short max_len = max_chars_total >> 1;
	short max_chars = max_len - 1;
	short head_len, a, len, inserted = 0;
	char temp[128];

	if (max_len <= 0)
		return;

	head_len = pos;
	if (head_len < 0)
		head_len = 0;
	else if (head_len > max_chars)
		head_len = max_chars;
	stccpy(temp, real_buf, head_len + 1);
	head_len = (short)strlen(temp);

	a = max_chars - old_num;
	if (a < 0)
		a = 0;
	if ((len = (short)strlen(clip)) > a)
		len = a;
	if (len > 0)
	{
		stccpy(temp + head_len, clip, len + 1);
		inserted = len;
	}
	if (pos >= 0 && pos < old_num)
		L_StrConcat(temp, real_buf + pos, max_len);

	stccpy(real_buf, temp, max_len);
	{
		short n = (short)strlen(real_buf);
		short i;
		for (i = 0; i < n; i++)
			asterisks[i] = '*';
		asterisks[n] = 0;
	}
	(void)inserted;
}

/* -------------------------------------------------------------------------- */
/* Test groups                                                                */
/* -------------------------------------------------------------------------- */

static void test_stccpy(void)
{
	char *g = malloc(4);
	memset(g, 'X', 4);
	assert(stccpy(NULL, "abc", 4) == 0);
	assert(stccpy(g, "abc", 0) == 0 && g[0] == 'X');
	assert(stccpy(g, "abc", -5) == 0 && g[0] == 'X');
	assert(stccpy(g, "abc", 1) == 1 && strcmp(g, "") == 0);
	assert(stccpy(g, "ab", 4) == 3 && strcmp(g, "ab") == 0);
	assert(stccpy(g, "abcdef", 4) == 4 && strcmp(g, "abc") == 0);
	free(g);
}

static void test_real_strings_c(void)
{
	char buf[8];

	strcpy(buf, "KEEP");
	assert(L_StrCombine(buf, "abc", "def", 0) == 0 && strcmp(buf, "KEEP") == 0);
	assert(L_StrCombine(buf, "abc", "def", -3) == 0 && strcmp(buf, "KEEP") == 0);
	assert(L_StrCombine(buf, "abc", "def", 1) == 0 && strcmp(buf, "") == 0);
	assert(L_StrCombine(buf, "abc", "def", 8) == 1 && strcmp(buf, "abcdef") == 0);
	/* Current off-by-one in strings.c:57: exact fit (a + b == lim - 1) returns 0 */
	assert(L_StrCombine(buf, "abcd", "efg", 8) == 0 && strcmp(buf, "abcdefg") == 0);
	assert(L_StrCombine(buf, "abcd", "efgh", 7) == 0 && strcmp(buf, "abcdef") == 0);
	assert(L_StrCombine(NULL, "a", "b", 8) == 0);

	strcpy(buf, "1234567");
	assert(L_StrConcat(buf, "xyz", 5) == 0 && strcmp(buf, "1234") == 0);
	assert(L_StrConcat(buf, "z", 0) == 0 && strcmp(buf, "1234") == 0);
	assert(L_StrConcat(buf, "z", -2) == 0 && strcmp(buf, "1234") == 0);
	assert(L_StrConcat(NULL, "x", 5) == 0);

	assert(L_Atoh((unsigned char *)"", 4) == 0);
	assert(L_Atoh((unsigned char *)"zz", 4) == 0);
	assert(L_Atoh((unsigned char *)"1a2F", 4) == 0x1a2fU);
	assert(L_Atoh((unsigned char *)"deadbeef", 4) == 0xdeadU);
	assert(L_Atoh((unsigned char *)"3f:rest", 8) == 0x3fU);
}

static void test_real_64bit_c(void)
{
	char *b1 = malloc(1), *b2 = malloc(2), *b32 = malloc(32);
	UQUAD v = 0, q = 0, r = 0;

	v = 1005ULL;
	L_DivideU64(&v, 10, &r, &q);
	assert(q == 100ULL && r == 5ULL);

	v = 0;
	L_ItoaU64(&v, b1, -1, 0);
	L_ItoaU64(&v, b1, 0, 0);
	L_ItoaU64(&v, b1, 1, 0);
	assert(strcmp(b1, "") == 0);
	L_ItoaU64(&v, NULL, 10, 0);

	v = 100ULL;
	L_ItoaU64(&v, b32, 4, ',');
	assert(strcmp(b32, "100") == 0);
	v = 1000ULL;
	L_ItoaU64(&v, b32, 32, ',');
	assert(strcmp(b32, "1,000") == 0);
	v = 18446744073709551615ULL;
	L_ItoaU64(&v, b32, 32, ',');
	assert(strcmp(b32, "18,446,744,073,709,551,615") == 0);
	L_ItoaU64(&v, b2, 2, ',');
	assert(strlen(b2) <= 1);

	L_DivideToString64(b1, -1, &v, 10, 1, 0);
	L_DivideToString64(b1, 0, &v, 10, 1, 0);
	L_DivideToString64(b1, 1, &v, 0, 0, 0);
	assert(strcmp(b1, "") == 0);
	L_DivideToString64(b2, 2, &v, 0, 0, 0);
	assert(strcmp(b2, "0") == 0);
	v = 199ULL;
	L_DivideToString64(b32, 32, &v, 100, 1, 0);
	assert(strcmp(b32, "2") == 0);
	v = 125ULL;
	L_DivideToString64(b32, 32, &v, 100, 1, 0);
	assert(strcmp(b32, "1.3") == 0); /* rem100=25 -> +5=30 -> "%02ld" -> "30" -> "3" */
	/* Pre-existing bug in 64bit.c:130 (and misc.c:481): uses "%0<places+1>ld" for 2-digit rem100,
	 * so places=2 formats 25 as "025" and chops to "02" ("1.02" instead of "1.25"). */
	L_DivideToString64(b32, 32, &v, 100, 2, 0);
	assert(strcmp(b32, "1.02") == 0);
	L_DivideToString64(b32, 4, &v, 100, 2, 0);
	assert(strcmp(b32, "1.0") == 0);

	v = 500ULL;
	L_BytesToString64(&v, NULL, 8, 0, 0);
	L_BytesToString64(&v, b1, -1, 0, 0);
	L_BytesToString64(&v, b2, 2, 0, 0);
	assert(strcmp(b2, "0") == 0);
	v = 1024ULL;
	L_BytesToString64(&v, b32, 32, 0, 0);
	assert(strcmp(b32, "1K") == 0);
	v = 5ULL * 1024 * 1024;
	L_BytesToString64(&v, b32, 32, 0, 0);
	assert(strcmp(b32, "5M") == 0);
	v = 2ULL * 1024 * 1024 * 1024;
	L_BytesToString64(&v, b32, 32, 0, 0);
	assert(strcmp(b32, "2G") == 0);
	v = 2ULL * 1024 * 1024 * 1024 * 1024;
	L_BytesToString64(&v, b32, 32, 0, 0);
	assert(strcmp(b32, "2T") == 0);
	v = (UQUAD)1024 * 1024 * 1024 * 1024 * 1024 * 2;
	L_BytesToString64(&v, b32, 3, 0, 0);
	assert(strcmp(b32, "HU") == 0);
	L_BytesToString64(&v, b32, 32, 0, 0);
	assert(strcmp(b32, "HUGE") == 0);

	/* Real L_Examine*64 and L_Match*64 with 2.5 GB signed LONG fib_Size and overlaid fib_Size64 */
	{
		FileInfoBlock64 fib;
		_Alignas(UQUAD) struct AnchorPath ap;

		memset(&mock_dos, 0, sizeof(mock_dos));
		mock_dos.examine_ok = 1;
		mock_dos.examine_fib_size = (LONG)0xA0000000U;
		mock_dos.match_error = 0;

		memset(&fib, 0, sizeof(fib));
		fib.fib_Size64 = 0xDEADBEEFCAFEBABEULL;
		assert(L_ExamineLock64(1, &fib) == 1 && fib.fib_Size64 == 0x00000000A0000000ULL);
		memset(&fib, 0, sizeof(fib));
		fib.fib_Size64 = 0xDEADBEEFCAFEBABEULL;
		assert(L_ExamineNext64(1, &fib) == 1 && fib.fib_Size64 == 0x00000000A0000000ULL);
		memset(&fib, 0, sizeof(fib));
		fib.fib_Size64 = 0xDEADBEEFCAFEBABEULL;
		assert(L_ExamineHandle64(1, &fib) == 1 && fib.fib_Size64 == 0x00000000A0000000ULL);

		memset(&ap, 0, sizeof(ap));
		((FileInfoBlock64 *)&ap.ap_Info)->fib_Size64 = 0xDEADBEEFCAFEBABEULL;
		assert(L_MatchFirst64("*", &ap) == 0);
		assert(((FileInfoBlock64 *)&ap.ap_Info)->fib_Size64 == 0x00000000A0000000ULL);
		memset(&ap, 0, sizeof(ap));
		((FileInfoBlock64 *)&ap.ap_Info)->fib_Size64 = 0xDEADBEEFCAFEBABEULL;
		assert(L_MatchNext64(&ap) == 0);
		assert(((FileInfoBlock64 *)&ap.ap_Info)->fib_Size64 == 0x00000000A0000000ULL);

		/* Failure must not overwrite fib_Size64 */
		mock_dos.examine_ok = 0;
		mock_dos.match_error = 205;
		fib.fib_Size64 = 0x1122334455667788ULL;
		assert(L_ExamineLock64(1, &fib) == 0 && fib.fib_Size64 == 0x1122334455667788ULL);
		assert(L_ExamineNext64(1, &fib) == 0 && fib.fib_Size64 == 0x1122334455667788ULL);
		assert(L_ExamineHandle64(1, &fib) == 0 && fib.fib_Size64 == 0x1122334455667788ULL);

		((FileInfoBlock64 *)&ap.ap_Info)->fib_Size64 = 0x1122334455667788ULL;
		assert(L_MatchFirst64("*", &ap) == 205);
		assert(((FileInfoBlock64 *)&ap.ap_Info)->fib_Size64 == 0x1122334455667788ULL);
		assert(L_MatchNext64(&ap) == 205);
		assert(((FileInfoBlock64 *)&ap.ap_Info)->fib_Size64 == 0x1122334455667788ULL);
	}

	free(b1);
	free(b2);
	free(b32);
}

static void test_misc_and_eliza(void)
{
	char p[16] = "DH0:foo/bar";
	char fp[6];
	char ex[10] = "hi  world";

	assert(strreplace_impl(p, "", "X:", 1, sizeof(p)) == 0);
	assert(strreplace_impl(p, "DH0:foo", "X:", 1, sizeof(p)) == 0);
	fail_next_alloc = 1;
	assert(strreplace_impl(p, "DH0:foo/", "X:", 1, sizeof(p)) == 0);
	assert(strcmp(p, "DH0:foo/bar") == 0);
	assert(strreplace_impl(p, "DH0:foo/", "VERY_LONG_NAME:", 1, sizeof(p)) == 1);
	assert(strlen(p) < sizeof(p));

	final_path_impl("DH0:very/long/dirname/", fp, sizeof(fp));
	assert(strcmp(fp, "dirna") == 0);
	final_path_impl("DH0:", fp, sizeof(fp));
	assert(strcmp(fp, "DH0:") == 0);
	final_path_impl("", fp, sizeof(fp));
	assert(strcmp(fp, "") == 0);

	assert(isdevice_impl(NULL) == 0);
	assert(isdevice_impl("") == 0);
	assert(isdevice_impl("DH0:") == 1);
	assert(isdevice_impl("DH0:dir") == 0);

	assert(netprot_impl(NULL) == 0);
	assert(netprot_impl("") == 0);
	assert(netprot_impl("rw") == (FIBF_GRP_READ | FIBF_GRP_WRITE));
	assert(netprot_impl("rwedrwed") ==
		   (FIBF_GRP_READ | FIBF_GRP_WRITE | FIBF_GRP_EXECUTE | FIBF_GRP_DELETE |
			FIBF_OTR_READ | FIBF_OTR_WRITE | FIBF_OTR_EXECUTE | FIBF_OTR_DELETE));

	exchange_words_impl(ex, sizeof(ex), -1, 2, "x");
	exchange_words_impl(ex, sizeof(ex), 2, 2, " REALLY LONG ");
	assert(strlen(ex) < sizeof(ex));
}

static void test_secure_insert_paste(void)
{
	char work[32];
	char *real = work + 16;

	memset(work, 0, sizeof(work));
	strcpy(work, "******");
	strcpy(real, "secret");
	secure_insert_paste_impl(work, real, sizeof(work), 3, 6, "XY");
	assert(strcmp(real, "secXYret") == 0);
	assert(strcmp(work, "********") == 0);

	/* Clamped to max_len - 1 = 15 */
	memset(work, 0, sizeof(work));
	strcpy(work, "**********");
	strcpy(real, "0123456789");
	secure_insert_paste_impl(work, real, sizeof(work), 5, 10, "ABCDEFGHIJK");
	assert(strlen(real) == 15);
	assert(strlen(work) == 15);
}

static void test_simplereq_button_reflow(void)
{
	/* Hungarian Replace-requester widths at Topaz 8 (656px single row on 640px screen) */
	const int gad_x_extra = 16;
	const int gad_x_space = 8;
	const int text_w[6] = {72, 112, 64, 120, 64, 88};
	const int avail_w = 640 - 2 - 2 - 10; /* 2px borders + 10px padding = 626px */
	int row[6], left[6], width[6];
	int i, j, row_w = 0, x = 3, r = 0, rows = 1, max_row_w = 0;

	/* Confirm single-row width exceeds available width */
	{
		int total = 0;
		for (i = 0; i < 6; i++)
			total += (i > 0 ? gad_x_space : 0) + text_w[i] + gad_x_extra;
		assert(total == 656 && total > avail_w);
	}

	/* Greedy reflow matching simplerequest.c */
	for (i = 0; i < 6; i++)
	{
		int btn_w = text_w[i] + gad_x_extra;
		if (btn_w > avail_w)
			btn_w = avail_w;
		if (row_w > 0 && row_w + gad_x_space + btn_w > avail_w)
		{
			if (row_w > max_row_w)
				max_row_w = row_w;
			r++;
			rows++;
			row_w = 0;
			x = 3;
		}
		row[i] = r;
		left[i] = x;
		width[i] = btn_w;
		row_w += (row_w > 0 ? gad_x_space : 0) + btn_w;
		x += btn_w + gad_x_space;
	}
	if (row_w > max_row_w)
		max_row_w = row_w;

	assert(rows == 2);
	assert(max_row_w <= avail_w);

	/* Right-justify final button inside win_inner_w = max_row_w + 10 */
	left[5] = (max_row_w + 10) - 3 - width[5];

	/* Verify no two buttons on the same row overlap and all fit inside window */
	for (i = 0; i < 6; i++)
	{
		assert(left[i] >= 3);
		assert(left[i] + width[i] <= max_row_w + 10 - 3);
		for (j = i + 1; j < 6; j++)
		{
			if (row[i] == row[j])
				assert(left[i] + width[i] <= left[j] || left[j] + width[j] <= left[i]);
		}
	}

	/* Case where simple_build plans 2 rows (624 > 622) but _simplereq_open fits 1 row (624 <= 626) */
	{
		const int w3[3] = {48 * 8 + gad_x_extra, 12 * 8 + gad_x_extra, 10 * 8 + gad_x_extra};
		const int build_budget = 640 - 4 - 4 - 10; /* 622px */
		const int max_text_width = build_budget;   /* wide 76-char message clamped to 622px */
		const int win_inner_w = build_budget + 10; /* 632px */
		const int open_avail_w = win_inner_w - 6;  /* 626px */
		int total_gad_w = w3[0] + w3[1] + w3[2];
		int single_row_w = total_gad_w + 2 * gad_x_space;
		int space, l0, l1, l2;

		assert(single_row_w > build_budget && single_row_w <= open_avail_w);
		assert(total_gad_w + 2 * gad_x_space <= max_text_width + 4);
		space = (max_text_width + 4 - total_gad_w) / 2;
		assert(space >= gad_x_space);
		l0 = 3;
		l1 = l0 + w3[0] + space;
		l2 = win_inner_w - 3 - w3[2];
		assert(l0 + w3[0] + gad_x_space <= l1);
		assert(l1 + w3[1] + gad_x_space <= l2);
		assert(l2 + w3[2] <= win_inner_w - 3);
	}
}

static void test_real_buffered_io_c(void)
{
	char *line1 = malloc(1);
	char *line5 = malloc(5);
	APTR bf;

	/* OpenBuf failure paths: OOM and failed Open() */
	memset(&mock_dos, 0, sizeof(mock_dos));
	fail_next_alloc_vec = 1;
	assert(L_OpenBuf("test", 0, 8) == NULL);
	mock_dos.open_ok = 0;
	assert(L_OpenBuf("test", 0, 8) == NULL);
	assert(L_CloseBuf(NULL) == 0);

	/* ReadBufLine edge cases against real L_ReadBufLine / L_ReadBuf */
	memset(&mock_dos, 0, sizeof(mock_dos));
	mock_dos.open_ok = 1;
	mock_dos.short_write_cap = -1;
	mock_dos.input = "0123456789\nnext\n";
	mock_dos.input_len = strlen(mock_dos.input);
	bf = L_OpenBuf("test", 0, 4);
	assert(bf != NULL && L_FHFromBuf(bf) == (BPTR)0x1234);
	assert(L_ReadBufLine(bf, line1, 0) == -1);
	assert(L_ReadBufLine(bf, line1, -3) == -1);
	assert(L_ReadBufLine(bf, line1, 1) == 0 && strcmp(line1, "") == 0);
	assert(L_ReadBufLine(bf, line5, 5) == 4 && strcmp(line5, "next") == 0);
	assert(L_ReadBufLine(bf, line5, 5) == -1);
	assert(L_CloseBuf(bf) == 0 && mock_dos.close_calls == 1);

	/* Over-capacity line consumes newline so next line reads cleanly */
	memset(&mock_dos, 0, sizeof(mock_dos));
	mock_dos.open_ok = 1;
	mock_dos.short_write_cap = -1;
	mock_dos.input = "0123456789\nnext\n";
	mock_dos.input_len = strlen(mock_dos.input);
	bf = L_OpenBuf("test", 0, 4);
	assert(L_ReadBufLine(bf, line5, 5) == 4 && strcmp(line5, "0123") == 0);
	assert(L_ReadBufLine(bf, line5, 5) == 4 && strcmp(line5, "next") == 0);
	assert(L_ReadBufLine(bf, line5, 5) == -1);
	assert(L_CloseBuf(bf) == 0);

	/* Exact-capacity line (size - 1 chars before '\n') consumes '\n' */
	memset(&mock_dos, 0, sizeof(mock_dos));
	mock_dos.open_ok = 1;
	mock_dos.short_write_cap = -1;
	mock_dos.input = "0123\nnext\n";
	mock_dos.input_len = strlen(mock_dos.input);
	bf = L_OpenBuf("test", 0, 4);
	assert(L_ReadBufLine(bf, line5, 5) == 4 && strcmp(line5, "0123") == 0);
	assert(L_ReadBufLine(bf, line5, 5) == 4 && strcmp(line5, "next") == 0);
	assert(L_ReadBufLine(bf, line5, 5) == -1);
	assert(L_CloseBuf(bf) == 0);

	/* WriteBuf / FlushBuf short write error propagation */
	memset(&mock_dos, 0, sizeof(mock_dos));
	mock_dos.open_ok = 1;
	mock_dos.short_write_cap = 2; /* simulate disk full short write */
	bf = L_OpenBuf("test", 0, 4);
	assert(L_WriteBuf(bf, "bad", -2) == -1);
	assert(L_WriteBuf(bf, "bad", 0) == 0);
	assert(L_WriteBuf(bf, "abcdef", 6) == 2); /* > buffer_size goes direct */
	assert(L_WriteBuf(bf, "abcd", 4) == -1);  /* buffer fills and flush fails */
	assert(L_CloseBuf(bf) == 0);

	/* SeekBuf and ReadBuf propagate FlushBuf failure instead of losing state */
	memset(&mock_dos, 0, sizeof(mock_dos));
	mock_dos.open_ok = 1;
	mock_dos.short_write_cap = 1;
	mock_dos.input = "0123456789";
	mock_dos.input_len = strlen(mock_dos.input);
	bf = L_OpenBuf("test", 0, 4);
	assert(L_WriteBuf(bf, "ab", 2) == 2);
	assert(L_SeekBuf(bf, 0, OFFSET_BEGINNING) == -1);
	assert(L_WriteBuf(bf, "ab", 2) == 2);
	assert(L_ReadBuf(bf, line5, 1) == -1);
	assert(L_CloseBuf(bf) == 0);

	/* Normal WriteBuf with size=-1 (strlen) and FlushBuf on CloseBuf */
	memset(&mock_dos, 0, sizeof(mock_dos));
	mock_dos.open_ok = 1;
	mock_dos.short_write_cap = -1;
	bf = L_OpenBuf("test", 0, 4);
	assert(L_WriteBuf(bf, "hi", -1) == 2);
	assert(L_CloseBuf(bf) == 2);
	assert(mock_dos.written_len == 2 && memcmp(mock_dos.written, "hi", 2) == 0);

	/* ReadBuf invalid sizes and in-buffer seek */
	memset(&mock_dos, 0, sizeof(mock_dos));
	mock_dos.open_ok = 1;
	mock_dos.short_write_cap = -1;
	mock_dos.input = "abcdef";
	mock_dos.input_len = strlen(mock_dos.input);
	bf = L_OpenBuf("test", 0, 4);
	assert(L_ReadBuf(bf, line5, 0) == 0);
	assert(L_ReadBuf(bf, line5, -1) == -1);
	assert(L_ReadBuf(bf, line5, 2) == 2 && memcmp(line5, "ab", 2) == 0);
	assert(L_SeekBuf(bf, -1, OFFSET_CURRENT) == 2);
	assert(L_ReadBuf(bf, line5, 2) == 2 && memcmp(line5, "bc", 2) == 0);
	assert(L_CloseBuf(bf) == 0);

	free(line1);
	free(line5);
}

int main(void)
{
	test_stccpy();
	test_real_strings_c();
	test_real_64bit_c();
	test_misc_and_eliza();
	test_secure_insert_paste();
	test_simplereq_button_reflow();
	test_real_buffered_io_c();
	printf("ALL STRING SAFETY TESTS PASSED\n");
	return 0;
}
