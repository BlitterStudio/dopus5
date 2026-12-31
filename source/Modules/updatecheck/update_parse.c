/*

Directory Opus 5
Copyright 2026 Dimitris Panokostas

This program is free software; you can redistribute it and/or
modify it under the terms of the AROS Public License version 1.1.

*/

// Parsing for the update check. No Amiga dependencies: tests/update_parse_tests.c
// builds this file on the host.

#include "update_parse.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

// Read a decimal number of up to nine digits; returns the text behind it
const char *update_parse_number(const char *text, unsigned long *value)
{
	short digits = 0;

	for (*value = 0; *text >= '0' && *text <= '9'; ++text)
	{
		if (++digits > 9)
			return NULL;
		*value = *value * 10 + (*text - '0');
	}

	return digits ? text : NULL;
}

// "v5.109"
static int parse_tag(const char *tag, struct update_release *release)
{
	if (*tag == 'v')
		++tag;

	return (tag = update_parse_number(tag, &release->version)) && *tag == '.' &&
		   (tag = update_parse_number(tag + 1, &release->revision)) && !*tag;
}

// "sha256:<64 hex digits>"
static int parse_digest(const char *text, unsigned char *digest)
{
	short a;

	if (strncmp(text, "sha256:", 7) || strlen(text += 7) != 64)
		return 0;

	for (a = 0; a < 64; a++)
	{
		unsigned char ch = text[a];

		if (!isxdigit(ch))
			return 0;
		ch = isdigit(ch) ? ch - '0' : tolower(ch) - 'a' + 10;
		digest[a / 2] = (a & 1) ? digest[a / 2] | ch : ch << 4;
	}

	return 1;
}

static const char *json_space(const char *p)
{
	while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
		++p;
	return p;
}

// Copy the string at p, or skip it if out is 0; returns the text behind it.
// A string that does not fit comes back empty: none of the wanted ones is that long.
static const char *json_string(const char *p, char *out, size_t size)
{
	size_t len = 0;

	if (*p != '"')
		return NULL;

	while (*++p != '"')
	{
		if (!*p || (*p == '\\' && !*++p))
			return NULL;
		if (out && len < size)
			out[len++] = *p;
	}

	if (out)
		out[(len < size) ? len : 0] = 0;
	return p + 1;
}

// Skip the value at p, whatever it holds; returns the text behind it
static const char *json_skip(const char *p)
{
	long depth = 0;

	do
	{
		p = json_space(p);
		if (*p == '"')
		{
			if (!(p = json_string(p, NULL, 0)))
				return NULL;
		}
		else if (*p == '{' || *p == '[')
		{
			++depth;
			++p;
		}
		else if (depth && (*p == '}' || *p == ']'))
		{
			--depth;
			++p;
		}
		else if (depth && (*p == ',' || *p == ':'))
			++p;
		else
		{
			const char *start = p;

			// Number, true, false or null
			while (isalnum((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.')
				++p;
			if (p == start)
				return NULL;
		}
	} while (depth);

	return p;
}

// Step to an object's next member. *pos is at the '{' or behind the previous value
// and moves to the member's value. Returns 0 at the end of the object, -1 on error.
static int json_member(const char **pos, char *key, size_t size)
{
	const char *p = json_space(*pos);

	if (*p == '{' && *json_space(p + 1) == '}')
		p = json_space(p + 1);
	if (*p == '}')
	{
		*pos = p + 1;
		return 0;
	}

	if ((*p != '{' && *p != ',') || !(p = json_string(json_space(p + 1), key, size)))
		return -1;

	p = json_space(p);
	if (*p != ':')
		return -1;
	*pos = json_space(p + 1);
	return 1;
}

// Read one release asset, and keep it if it is the wanted archive
static const char *parse_asset(const char *p, const char *wanted, struct update_release *release)
{
	char key[32], name[64] = "", url[256] = "", digest[80] = "";
	unsigned long size = 0;
	int more;

	while ((more = json_member(&p, key, sizeof(key))) > 0)
	{
		const char *value = p;

		if (!(p = json_skip(p)))
			return NULL;

		// These can be null, which leaves the defaults
		if (!strcmp(key, "name"))
			json_string(value, name, sizeof(name));
		else if (!strcmp(key, "browser_download_url"))
			json_string(value, url, sizeof(url));
		else if (!strcmp(key, "digest"))
			json_string(value, digest, sizeof(digest));
		else if (!strcmp(key, "size") && !update_parse_number(value, &size))
			return NULL;
	}
	if (more < 0)
		return NULL;

	// An archive that cannot be checked is not offered
	if (!strcmp(name, wanted) && *url && size && parse_digest(digest, release->digest))
	{
		release->has_archive = 1;
		strcpy(release->name, name);
		strcpy(release->url, url);
		release->size = size;
	}

	return p;
}

// Read GitHub's description of a release and find the archive for a build target
// (a name from source/makefile.platform). Returns 0 if the text is not one.
int update_parse_release(const char *json, const char *target, struct update_release *release)
{
	char key[32], tag[32] = "", wanted[64];
	const char *p = json, *assets = NULL;
	int more;

	memset(release, 0, sizeof(*release));

	if (*json_space(p) != '{')
		return 0;
	while ((more = json_member(&p, key, sizeof(key))) > 0)
	{
		const char *value = p;

		if (!(p = json_skip(p)))
			return 0;
		if (!strcmp(key, "tag_name"))
			json_string(value, tag, sizeof(tag));
		else if (!strcmp(key, "assets"))
			assets = value;
	}
	if (more < 0 || !assets || *assets != '[' || !parse_tag(tag, release))
		return 0;

	snprintf(wanted, sizeof(wanted), "DOpus%lu_%lu_%s.lha", release->version, release->revision, target);

	// assets is at the '[' or at the ',' between two assets
	do
	{
		assets = json_space(assets + 1);
		if (*assets != '{')
			break;
		if (!(assets = parse_asset(assets, wanted, release)))
			return 0;
		assets = json_space(assets);
	} while (*assets == ',');

	return *assets == ']';
}

// Read the version from an Aminet readme. Returns 0 if it has none.
int update_parse_readme(const char *readme, struct update_release *release)
{
	char version[32];

	memset(release, 0, sizeof(*release));

	// The fields look like HTTP headers, and "Short:" comes first
	return update_http_header(readme, "Version", version, sizeof(version)) && parse_tag(version, release);
}

// Split a URL with the given scheme ("https://"); any other is refused
int update_split_url(const char *url, const char *scheme, char *host, size_t host_size, const char **path)
{
	size_t len = strlen(scheme);

	if (strncmp(url, scheme, len))
		return 0;
	url += len;

	// User names and ports are not needed
	len = strcspn(url, "/:@?#");
	if (!len || len >= host_size || url[len] != '/')
		return 0;

	memcpy(host, url, len);
	host[len] = 0;
	*path = url + len;
	return 1;
}

// "HTTP/1.1 200 OK"; 0 if it is something else
int update_http_status(const char *headers)
{
	unsigned long status;

	if (strncmp(headers, "HTTP/1.", 7) || !headers[7] || headers[8] != ' ' ||
		!update_parse_number(headers + 9, &status) || status > 999)
		return 0;
	return (int)status;
}

// Get the value of a header line; 0 if it is missing or does not fit
int update_http_header(const char *headers, const char *name, char *out, size_t out_size)
{
	size_t name_len = strlen(name), len;

	while ((headers = strchr(headers, '\n')))
	{
		const char *p = ++headers;
		size_t a;

		for (a = 0; a < name_len && tolower((unsigned char)p[a]) == tolower((unsigned char)name[a]); a++)
			;
		if (a < name_len || p[a] != ':')
			continue;

		p += name_len + 1;
		while (*p == ' ' || *p == '\t')
			++p;
		len = strcspn(p, "\r\n");
		if (len >= out_size)
			return 0;
		memcpy(out, p, len);
		out[len] = 0;
		return 1;
	}

	return 0;
}

// Does a file name from the archive stay in the drawer it is unpacked to?
// In an AmigaDOS path an empty part ("/x" or "a//b") means the parent.
int update_safe_path(const char *path)
{
	return *path && *path != '/' && !strchr(path, ':') && !strstr(path, "//");
}
