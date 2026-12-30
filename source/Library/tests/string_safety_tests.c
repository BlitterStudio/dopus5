/*
 * Host unit tests for string, 64-bit, buffer, and helper safety fixes.
 * Compile and run with: make -C source/Library -f tests/makefile.tests test
 */

#include <assert.h>
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef uint64_t UQUAD;
typedef uint32_t ULONG;
typedef int32_t BOOL;
typedef uintptr_t BSTR;
typedef uint8_t UBYTE;
#define strnicmp strncasecmp
#define FIBF_GRP_READ    (1L << 12)
#define FIBF_GRP_WRITE   (1L << 11)
#define FIBF_GRP_EXECUTE (1L << 10)
#define FIBF_GRP_DELETE  (1L << 9)
#define FIBF_OTR_READ    (1L << 16)
#define FIBF_OTR_WRITE   (1L << 15)
#define FIBF_OTR_EXECUTE (1L << 14)
#define FIBF_OTR_DELETE  (1L << 13)

static int fail_next_alloc = 0;
static void *mock_alloc(size_t sz)
{
	if (fail_next_alloc)
	{
		fail_next_alloc = 0;
		return NULL;
	}
	return calloc(1, sz);
}

/* Test the real stccpy implementation directly */
#include "../amiga.c"

static BOOL str_concat_impl(char *buf, const char *cat, int lim)
{
	int a, b;

	if (!buf || lim <= 0)
		return 0;

	a = (int)strlen(cat);
	b = (int)strlen(buf);
	--lim;
	if (b > lim)
	{
		buf[lim] = 0;
		return 0;
	}
	if (a < lim - b)
	{
		if (a > 0)
			strncpy(&buf[b], cat, a);
		buf[b + a] = 0;
		return 1;
	}
	if (lim > b)
		strncpy(&buf[b], cat, lim - b);
	buf[lim] = 0;
	return 0;
}

static BOOL str_combine_impl(char *buf, const char *one, const char *two, int lim)
{
	int a;

	if (!buf || lim <= 0)
		return 0;

	a = (int)strlen(one);
	if (a >= lim)
		a = lim - 1;
	if (a > 0)
		strncpy(buf, one, a);
	buf[a] = 0;
	return str_concat_impl(buf, two, lim);
}

static void itoa_u64_impl(UQUAD *num, char *str, int str_size, char sep)
{
	char *s, *end;
	int pos = 1;
	UQUAD number = *num;
	UQUAD remainder;

	if (!str || str_size <= 0)
		return;

	end = &str[str_size];
	s = end - 1;
	*s = '\0';

	do
	{
		if (s <= str)
			break;
		remainder = number % 10;
		number /= 10;
		*--s = (char)('0' + remainder);
		if (sep && number > 0 && (pos % 3) == 0)
		{
			if (s <= str)
				break;
			*--s = sep;
		}
		pos++;
	} while (number > 0);

	if (s > str)
	{
		char *dst = str;
		while (s < end)
			*dst++ = *s++;
	}
}

static void divide_to_str64_impl(char *string, int str_size, UQUAD *bytes, ULONG div, char sep)
{
	UQUAD whole;

	if (!string || str_size <= 0)
		return;

	if (div == 0)
	{
		stccpy(string, "0", str_size);
		return;
	}

	whole = *bytes / div;
	itoa_u64_impl(&whole, string, str_size, sep);
}

static void bytes_to_str64_impl(UQUAD *bytes, char *string, int str_size, char sep)
{
	UQUAD numbytes = *bytes;
	ULONG div = 0;
	const char *size_str = "K";

	if (!string || str_size <= 0)
		return;

	if (numbytes < 1024)
	{
		stccpy(string, "0K", str_size);
		return;
	}

	numbytes >>= 10;
	if (numbytes > (UQUAD)1024 * 1024 * 1024 * 1024)
		stccpy(string, "HUGE", str_size);
	else if (numbytes > 1073741824)
	{
		div = 1073741824;
		size_str = "T";
	}
	else if (numbytes > 1048576)
	{
		div = 1048576;
		size_str = "G";
	}
	else if (numbytes > 4096)
	{
		div = 1024;
		size_str = "M";
	}
	else
	{
		itoa_u64_impl(&numbytes, string, str_size, sep);
		str_concat_impl(string, "K", str_size);
	}

	if (div)
	{
		divide_to_str64_impl(string, str_size, &numbytes, div, sep);
		str_concat_impl(string, size_str, str_size);
	}
}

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
		str_concat_impl(string, tempbuf, buf_size);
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
	str_concat_impl(temp_storage, new_word, buf_size);
	str_concat_impl(temp_storage, string + word_start + word_len, buf_size);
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
		str_concat_impl(temp, real_buf + pos, max_len);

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

static void test_str_combine_concat(void)
{
	char buf[8];
	strcpy(buf, "KEEP");
	assert(str_combine_impl(buf, "abc", "def", 0) == 0 && strcmp(buf, "KEEP") == 0);
	assert(str_combine_impl(buf, "abc", "def", -3) == 0 && strcmp(buf, "KEEP") == 0);
	assert(str_combine_impl(buf, "abc", "def", 1) == 0 && strcmp(buf, "") == 0);
	assert(str_combine_impl(buf, "abc", "def", 8) == 1 && strcmp(buf, "abcdef") == 0);
	assert(str_combine_impl(buf, "abcd", "efgh", 7) == 0 && strcmp(buf, "abcdef") == 0);
	strcpy(buf, "1234567");
	assert(str_concat_impl(buf, "xyz", 5) == 0 && strcmp(buf, "1234") == 0);
	assert(str_concat_impl(NULL, "x", 5) == 0);
}

static void test_64bit_format(void)
{
	char *b1 = malloc(1), *b2 = malloc(2), *b32 = malloc(32);
	UQUAD v = 0;

	itoa_u64_impl(&v, b1, 0, 0);
	itoa_u64_impl(&v, b1, 1, 0);
	assert(strcmp(b1, "") == 0);
	v = 100ULL;
	itoa_u64_impl(&v, b32, 4, ',');
	assert(strcmp(b32, "100") == 0);
	v = 1000ULL;
	itoa_u64_impl(&v, b32, 32, ',');
	assert(strcmp(b32, "1,000") == 0);
	v = 18446744073709551615ULL;
	itoa_u64_impl(&v, b32, 32, ',');
	assert(strcmp(b32, "18,446,744,073,709,551,615") == 0);
	itoa_u64_impl(&v, b2, 2, ',');
	assert(strlen(b2) <= 1);

	divide_to_str64_impl(b1, 1, &v, 0, 0);
	assert(strcmp(b1, "") == 0);
	divide_to_str64_impl(b2, 2, &v, 0, 0);
	assert(strcmp(b2, "0") == 0);

	v = 500ULL;
	bytes_to_str64_impl(&v, b2, 2, 0);
	assert(strcmp(b2, "0") == 0);
	v = (UQUAD)1024 * 1024 * 1024 * 1024 * 1024 * 2;
	bytes_to_str64_impl(&v, b32, 3, 0);
	assert(strcmp(b32, "HU") == 0);
	bytes_to_str64_impl(&v, b32, 32, 0);
	assert(strcmp(b32, "HUGE") == 0);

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

	/* Clamped to half-buffer capacity (15 chars + NUL) */
	secure_insert_paste_impl(work, real, sizeof(work), 8, 8, "0123456789ABCDEF");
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
	/* Verify 2-4 GB fib_Size (signed LONG) converts without sign extension */
	{
		int32_t fib_size_2_5gb = (int32_t)0xA0000000U;
		UQUAD wrong = (UQUAD)fib_size_2_5gb;
		UQUAD fixed = (UQUAD)(ULONG)fib_size_2_5gb;
		assert(wrong == 0xFFFFFFFFA0000000ULL);
		assert(fixed == 0x00000000A0000000ULL);
	}
}

typedef struct
{
	const char *input;
	size_t input_len;
	size_t input_pos;
	long short_write_cap;
	char *buffer;
	long buffer_size;
	long write_total;
	long file_pos;
} MockBufFile;

static long mock_flush_buf(MockBufFile *f)
{
	long total = 0;

	if (f->write_total > 0)
	{
		long pending = f->write_total;
		total = (f->short_write_cap >= 0 && f->short_write_cap < pending) ? f->short_write_cap : pending;
		if (total > 0)
			f->file_pos += total;
		if (total >= 0 && total < pending)
			total = -1;
	}
	f->write_total = 0;
	return total;
}

static long mock_write_buf(MockBufFile *f, const char *data, long size)
{
	long write_size;

	if (size == -1)
		size = (long)strlen(data);
	else if (size < 0)
		return -1;
	if (size == 0)
		return 0;

	write_size = f->buffer_size - f->write_total;
	if (write_size > size)
		write_size = size;
	memcpy(f->buffer + f->write_total, data, (size_t)write_size);
	f->write_total += write_size;

	if (f->write_total >= f->buffer_size)
	{
		long err = mock_flush_buf(f);
		if (err < 0)
			return err;
		if (write_size < size)
		{
			memcpy(f->buffer, data + write_size, (size_t)(size - write_size));
			f->write_total += size - write_size;
		}
	}
	return size;
}

static long mock_read_buf_line(MockBufFile *f, char *data, long size)
{
	long read_size = 0;

	if (size < 1)
		return -1;
	*data = 0;
	while (1)
	{
		char ch;
		if (f->input_pos >= f->input_len)
		{
			if (read_size == 0)
				read_size = -1;
			break;
		}
		ch = f->input[f->input_pos++];
		if (ch == '\n')
			break;
		if (read_size < size - 1)
		{
			*(data++) = ch;
			*data = 0;
			++read_size;
		}
	}
	return read_size;
}

static void test_buffered_io_bounds_and_short_writes(void)
{
	char *line1 = malloc(1);
	char *line5 = malloc(5);
	char *wbuf = malloc(4);
	MockBufFile f;

	memset(&f, 0, sizeof(f));
	f.input = "0123456789\nnext\n";
	f.input_len = strlen(f.input);
	assert(mock_read_buf_line(&f, line1, 1) == 0 && strcmp(line1, "") == 0);
	assert(mock_read_buf_line(&f, line5, 5) == 4 && strcmp(line5, "next") == 0);
	assert(mock_read_buf_line(&f, line5, 5) == -1);

	/* Over-capacity line is truncated while consuming newline so next line reads cleanly */
	f.input_pos = 0;
	assert(mock_read_buf_line(&f, line5, 5) == 4 && strcmp(line5, "0123") == 0);
	assert(mock_read_buf_line(&f, line5, 5) == 4 && strcmp(line5, "next") == 0);
	assert(mock_read_buf_line(&f, line5, 5) == -1);

	/* Exact-capacity line (size - 1 chars before '\n') consumes '\n' */
	f.input = "0123\nnext\n";
	f.input_len = strlen(f.input);
	f.input_pos = 0;
	assert(mock_read_buf_line(&f, line5, 5) == 4 && strcmp(line5, "0123") == 0);
	assert(mock_read_buf_line(&f, line5, 5) == 4 && strcmp(line5, "next") == 0);
	assert(mock_read_buf_line(&f, line5, 5) == -1);

	memset(&f, 0, sizeof(f));
	f.buffer = wbuf;
	f.buffer_size = 4;
	f.short_write_cap = 2; /* simulate disk full short write */
	assert(mock_write_buf(&f, "abcdef", 6) == -1);
	assert(f.write_total == 0);

	f.short_write_cap = -1; /* normal write */
	f.file_pos = 0;
	assert(mock_write_buf(&f, "abcdef", 6) == 6);
	assert(f.file_pos == 4 && f.write_total == 2);

	free(line1);
	free(line5);
	free(wbuf);
}

int main(void)
{
	test_stccpy();
	test_str_combine_concat();
	test_64bit_format();
	test_misc_and_eliza();
	test_secure_insert_paste();
	test_simplereq_button_reflow();
	test_buffered_io_bounds_and_short_writes();
	printf("ALL STRING SAFETY TESTS PASSED\n");
	return 0;
}
