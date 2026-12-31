/*

Directory Opus 5
Copyright 2026 Dimitris Panokostas

This program is free software; you can redistribute it and/or
modify it under the terms of the AROS Public License version 1.1.

*/

#ifndef _UPDATE_PARSE_H
#define _UPDATE_PARSE_H

#include <stddef.h>

// The latest release, and its archive for one build target
struct update_release
{
	unsigned long version;
	unsigned long revision;
	int has_archive;  // The fields below are set
	char name[64];
	char url[256];
	unsigned long size;
	unsigned char digest[32];  // SHA-256
};

int update_parse_release(const char *json, const char *target, struct update_release *release);
int update_parse_readme(const char *readme, struct update_release *release);
int update_split_url(const char *url, const char *scheme, char *host, size_t host_size, const char **path);
int update_http_status(const char *headers);
int update_http_header(const char *headers, const char *name, char *out, size_t out_size);
const char *update_parse_number(const char *text, unsigned long *value);
int update_safe_path(const char *path);

#endif /* _UPDATE_PARSE_H */
