/* Static pieces of the two web pages (see webserver.c for the assembly). */

#pragma once

/* Everything up to and including "<title>"; the page title follows. */
extern const char WEBUI_HTML_HEAD[];

/* "</title>", the shared CSS and the opening "<body>". */
extern const char WEBUI_HTML_STYLE[];

/* Gear button for the header of the camera page, leads to the settings. */
extern const char WEBUI_GEAR_BUTTON[];

/* JavaScript that starts and stops the MJPEG stream and polls the status. */
extern const char WEBUI_INDEX_SCRIPT[];
