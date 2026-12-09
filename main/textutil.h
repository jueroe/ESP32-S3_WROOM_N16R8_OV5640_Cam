/* Escaping helpers for the hand-built HTML and JSON strings. */

#pragma once

#include <stddef.h>

/** Copy `source` into `target`, replacing the HTML special characters. */
void html_escape(const char *source, char *target, size_t size);

/** Copy `source` into `target` as the content of a JSON string. */
void json_escape(const char *source, char *target, size_t size);
