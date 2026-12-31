/*

Directory Opus 5
Copyright 2026 Dimitris Panokostas

This program is free software; you can redistribute it and/or
modify it under the terms of the AROS Public License version 1.1.

*/

#include "../update_parse.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond)                                                       \
	do                                                                    \
	{                                                                     \
		if (!(cond))                                                      \
		{                                                                 \
			printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); \
			++failures;                                                   \
		}                                                                 \
	} while (0)

#define HASH "00112233445566778899aabbccddeeffFFEEDDCCBBAA99887766554433221100"
#define ASSET(name, digest)                                                             \
	"{\"name\": \"" name "\", \"label\": null, \"uploader\": {\"name\": \"x\", \"l\": [1, {}, []]}," \
	" \"size\": 2134922, \"digest\": " digest ", \"browser_download_url\": \"https://github.com/" name "\"}"
#define GOOD "\"sha256:" HASH "\""

static void test_release(void)
{
	struct update_release release;
	static const char json[] =
		"{ \"body\": \"quote \\\" brace } \\\\\", \"draft\": false, \"assets\": [" ASSET("DOpus5_110_os3-68000.lha", GOOD) ", " ASSET(
			"DOpus5_110_os3.lha", GOOD) ", " ASSET("DOpus5_110_os4.lha", "null") "],\r\n \"tag_name\": \"v5.110\", \"n\": -1.5e+3 }";
	char cut[sizeof(json)];
	size_t len;

	CHECK(update_parse_release(json, "os3", &release));
	CHECK(release.version == 5 && release.revision == 110);
	CHECK(release.has_archive && release.size == 2134922);
	CHECK(!strcmp(release.name, "DOpus5_110_os3.lha"));
	CHECK(!strcmp(release.url, "https://github.com/DOpus5_110_os3.lha"));
	CHECK(release.digest[0] == 0x00 && release.digest[1] == 0x11 && release.digest[16] == 0xff &&
		  release.digest[31] == 0x00);

	CHECK(update_parse_release(json, "os3-68000", &release) && release.has_archive);
	CHECK(!strcmp(release.name, "DOpus5_110_os3-68000.lha"));

	// Not in the release, and one without a digest
	CHECK(update_parse_release(json, "mos", &release) && !release.has_archive && release.revision == 110);
	CHECK(update_parse_release(json, "os4", &release) && !release.has_archive);

	// An answer cut off anywhere is not a release
	for (len = 0; len < sizeof(json) - 1; len++)
	{
		memcpy(cut, json, len);
		cut[len] = 0;
		CHECK(!update_parse_release(cut, "os3", &release));
	}
}

static void test_not_a_release(void)
{
	struct update_release release;

	CHECK(!update_parse_release("", "os3", &release));
	CHECK(!update_parse_release("<html></html>", "os3", &release));
	CHECK(!update_parse_release("{}", "os3", &release));
	CHECK(!update_parse_release("{\"message\": \"API rate limit exceeded\"}", "os3", &release));
	CHECK(!update_parse_release("{\"tag_name\": \"v5.110\"}", "os3", &release));
	CHECK(!update_parse_release("{\"tag_name\": \"nightly\", \"assets\": []}", "os3", &release));
	CHECK(!update_parse_release("{\"tag_name\": \"v5.110-rc1\", \"assets\": []}", "os3", &release));
	CHECK(!update_parse_release("{\"tag_name\": \"v5.9999999999\", \"assets\": []}", "os3", &release));
	CHECK(!update_parse_release("{\"tag_name\": \"v5.110\", \"assets\": null}", "os3", &release));
	CHECK(update_parse_release("{\"tag_name\": \"v5.110\", \"assets\": [ ]}", "os3", &release) &&
		  !release.has_archive);

	// Bad digests
	CHECK(update_parse_release("{\"tag_name\":\"v5.110\",\"assets\":[" ASSET("DOpus5_110_os3.lha", "\"sha256:12\"") "]}",
							   "os3",
							   &release) &&
		  !release.has_archive);
	CHECK(update_parse_release("{\"tag_name\":\"v5.110\",\"assets\":[" ASSET("DOpus5_110_os3.lha", "\"md5:" HASH "\"") "]}",
							   "os3",
							   &release) &&
		  !release.has_archive);
}

static void test_url(void)
{
	char host[16];
	const char *path;

	CHECK(update_split_url("https://github.com/a/b?c=d", "https://", host, sizeof(host), &path));
	CHECK(!strcmp(host, "github.com") && !strcmp(path, "/a/b?c=d"));
	CHECK(!update_split_url("http://github.com/a", "https://", host, sizeof(host), &path));
	CHECK(update_split_url("http://aminet.net/a", "http://", host, sizeof(host), &path) && !strcmp(host, "aminet.net"));
	CHECK(!update_split_url("https://github.com", "https://", host, sizeof(host), &path));
	CHECK(!update_split_url("https:///a", "https://", host, sizeof(host), &path));
	CHECK(!update_split_url("https://github.com:80/a", "https://", host, sizeof(host), &path));
	CHECK(!update_split_url("https://github.com@evil/a", "https://", host, sizeof(host), &path));
	CHECK(!update_split_url("https://much-too-long.example/a", "https://", host, sizeof(host), &path));
	CHECK(!update_split_url("/relative", "https://", host, sizeof(host), &path));
}

static void test_readme(void)
{
	struct update_release release;

	CHECK(update_parse_readme("Short:        File manager\r\nVersion:      5.108\r\nArchitecture: i386-aros\n", &release));
	CHECK(release.version == 5 && release.revision == 108 && !release.has_archive);
	CHECK(update_parse_readme("Short: x\nVersion: 5.110\n\nVersion: 9.9\n", &release) && release.revision == 110);
	CHECK(!update_parse_readme("", &release));
	CHECK(!update_parse_readme("<html>\n<body>not found</body>\n", &release));
	CHECK(!update_parse_readme("Short: x\nVersion: 5\n", &release));
	CHECK(!update_parse_readme("Short: x\nVersion: %s.%n\n", &release));
}

static void test_http(void)
{
	static const char headers[] = "HTTP/1.1 302 Found\r\nX-Location: no\r\nLOCATION:  https://x/y \r\nEmpty:\r\n";
	char value[16];

	CHECK(update_http_status(headers) == 302);
	CHECK(update_http_status("HTTP/1.0 200\r\n") == 200);
	CHECK(update_http_status("HTTP/2 200\r\n") == 0);
	CHECK(update_http_status("HTTP/1.") == 0);
	CHECK(update_http_status("SSH-2.0") == 0);

	CHECK(update_http_header(headers, "Location", value, sizeof(value)) && !strcmp(value, "https://x/y "));
	CHECK(update_http_header(headers, "empty", value, sizeof(value)) && !*value);
	CHECK(!update_http_header(headers, "Content-Length", value, sizeof(value)));
	CHECK(!update_http_header(headers, "Location", value, 4));
}

static void test_path(void)
{
	CHECK(update_safe_path("DOpus5/Libs/dopus5.library"));
	CHECK(update_safe_path("Install DOpus5"));
	CHECK(!update_safe_path(""));
	CHECK(!update_safe_path("/x"));
	CHECK(!update_safe_path("a//b"));
	CHECK(!update_safe_path("SYS:C/Dir"));
}

int main(void)
{
	test_release();
	test_not_a_release();
	test_readme();
	test_url();
	test_http();
	test_path();

	if (failures)
		return 1;
	printf("update_parse tests passed\n");
	return 0;
}
