#include "webserver.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "board.h"
#include "camera.h"
#include "lamp.h"
#include "netcfg.h"
#include "textutil.h"
#include "thermal.h"
#include "webui.h"
#include "wifi.h"

static const char *TAG = "webserver";

#define STREAM_BOUNDARY      "esp32camframe"
#define STREAM_CONTENT_TYPE  "multipart/x-mixed-replace;boundary=" STREAM_BOUNDARY
#define STREAM_BOUNDARY_LINE "\r\n--" STREAM_BOUNDARY "\r\n"
#define STREAM_PART          "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n"

/* Room for the whole page; the settings page carries the network list too */
#define INDEX_PAGE_SIZE  8192
#define CONFIG_PAGE_SIZE 12288
/* head + style alone are already beyond 1 KB, plus title and detail text */
#define MESSAGE_PAGE_SIZE 3072

/* Networks shown in the settings page, and how long a scan is reused */
#define SCAN_MAX_APS 16
#define SCAN_CACHE_S 120

/* A viewer that receives no frame for this long is given up */
#define STREAM_MAX_EMPTY_FRAMES 5

static httpd_handle_t s_server;
static esp_timer_handle_t s_restart_timer;

static wifi_ap_info_t s_ap_list[SCAN_MAX_APS];
static int s_ap_count;
static int64_t s_ap_scan_us;

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

typedef struct {
    char *cursor;
    size_t left;
    bool ok;
} page_t;

static void page_add(page_t *page, const char *format, ...)
{
    if (!page->ok) {
        return;
    }
    va_list args;
    va_start(args, format);
    const int written = vsnprintf(page->cursor, page->left, format, args);
    va_end(args);
    if (written < 0 || (size_t)written >= page->left) {
        page->ok = false;
        return;
    }
    page->cursor += written;
    page->left -= (size_t)written;
}

/* Chip temperature as text for the HTML pages, with a decimal comma */
static void temperature_text(char *out, size_t size)
{
    float celsius = 0.0f;
    if (!thermal_read(&celsius)) {
        snprintf(out, size, "%s", "nicht verf&uuml;gbar");
        return;
    }
    snprintf(out, size, "%.1f &deg;C", celsius);
    for (char *c = out; *c != '\0'; c++) {
        if (*c == '.') {
            *c = ',';
        }
    }
}

/*
 * Relative reference to the root of the page set: "./" when the request is one
 * level below it, "../" one level deeper, and so on.
 *
 * The device never learns the prefix a reverse proxy mounts it under (e.g.
 * /cams/kamera1/).  It does not have to: a relative reference is resolved by
 * the browser against its own address, so the proxy prefix cancels out.  All
 * that matters is how many path segments the request URI has *below* that
 * root, and that is exactly what the server sees.
 */
static void root_reference(const char *uri, char *out, size_t size)
{
    if (out == NULL || size < 3) {
        return;
    }

    int slashes = 0;
    for (const char *c = uri; *c != '\0' && *c != '?' && *c != '#'; c++) {
        if (*c == '/') {
            slashes++;
        }
    }

    /* one "/" belongs to the root itself; every further one is a directory
     * the browser has to climb out of */
    const int levels = slashes > 1 ? slashes - 1 : 0;
    size_t used = 0;
    for (int i = 0; i < levels && used + 3 < size; i++) {
        memcpy(&out[used], "../", 3);
        used += 3;
    }
    if (used == 0) {
        memcpy(out, "./", 3);
        return;
    }
    out[used] = '\0';
}

static void url_decode(const char *source, size_t length, char *target, size_t size)
{
    size_t out = 0;
    for (size_t i = 0; i < length && out + 1 < size; i++) {
        const char c = source[i];
        if (c == '+') {
            target[out++] = ' ';
        } else if (c == '%' && i + 2 < length) {
            char hex[3] = {source[i + 1], source[i + 2], '\0'};
            char *end = NULL;
            const long value = strtol(hex, &end, 16);
            if (end == hex + 2 && value > 0) {
                target[out++] = (char)value;
                i += 2;
            } else {
                target[out++] = c;
            }
        } else {
            target[out++] = c;
        }
    }
    target[out] = '\0';
}

/* Value of `key` in an application/x-www-form-urlencoded body, already decoded */
static bool form_value(const char *body, const char *key, char *out, size_t size)
{
    const size_t key_length = strlen(key);
    const char *cursor = body;

    while (cursor != NULL && *cursor != '\0') {
        const char *end = strchr(cursor, '&');
        const size_t field_length = end != NULL ? (size_t)(end - cursor) : strlen(cursor);
        if (field_length >= key_length + 1 && strncmp(cursor, key, key_length) == 0 &&
            cursor[key_length] == '=') {
            url_decode(cursor + key_length + 1, field_length - key_length - 1, out, size);
            return true;
        }
        cursor = end != NULL ? end + 1 : NULL;
    }
    out[0] = '\0';
    return false;
}

static int receive_body(httpd_req_t *req, char *buffer, size_t size)
{
    int total = 0;
    int attempts = 0;
    while (total < (int)size) {
        const int read = httpd_req_recv(req, buffer + total, size - (size_t)total);
        if (read == HTTPD_SOCK_ERR_TIMEOUT && attempts++ < 3) {
            continue;
        }
        if (read <= 0) {
            break;
        }
        total += read;
    }
    buffer[total] = '\0';
    return total;
}

static bool parse_int(const char *text, int *value)
{
    char *end = NULL;
    const long parsed = strtol(text, &end, 10);
    if (end == text || *end != '\0') {
        return false;
    }
    *value = (int)parsed;
    return true;
}

static void refresh_scan(bool force)
{
    const int64_t age_s = (esp_timer_get_time() - s_ap_scan_us) / 1000000;
    if (!force && s_ap_scan_us != 0 && age_s < SCAN_CACHE_S) {
        return;
    }

    const int count = wifi_scan_networks(s_ap_list, SCAN_MAX_APS);
    s_ap_count = count > 0 ? count : 0;
    s_ap_scan_us = esp_timer_get_time();
}

static void restart_callback(void *argument)
{
    (void)argument;
    ESP_LOGW(TAG, "restarting with the new settings");
    esp_restart();
}

static void schedule_restart(void)
{
    if (s_restart_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = restart_callback,
            .name = "restart",
        };
        if (esp_timer_create(&args, &s_restart_timer) != ESP_OK) {
            s_restart_timer = NULL;
        }
    }
    if (s_restart_timer == NULL || esp_timer_start_once(s_restart_timer, 1500000) != ESP_OK) {
        ESP_LOGW(TAG, "cannot schedule the restart, doing it right away");
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
}

static esp_err_t send_message(httpd_req_t *req, int status, const char *title,
                              const char *detail)
{
    char *page = malloc(MESSAGE_PAGE_SIZE);
    if (page == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "kein Speicher");
    }

    char root[32];
    root_reference(req->uri, root, sizeof(root));

    const int written = snprintf(page, MESSAGE_PAGE_SIZE,
             "%s%s%s"
             "<header><a class=\"icon\" href=\"%s\" title=\"Zur Kamera\" "
             "aria-label=\"Zur Kamera\">&larr;</a><h1>%s</h1></header>"
             "<main><p class=\"note\" style=\"font-size:15px\">%s</p>"
             "<p class=\"note\"><a href=\"%s\">zur Kamera</a></p></main></body></html>",
             WEBUI_HTML_HEAD, title, WEBUI_HTML_STYLE, root, title, detail, root);
    if (written < 0 || (size_t)written >= MESSAGE_PAGE_SIZE) {
        ESP_LOGW(TAG, "message page truncated (%d of %d bytes)", written, MESSAGE_PAGE_SIZE);
    }

    httpd_resp_set_status(req, status == 200   ? "200 OK"
                               : status == 503 ? "503 Service Unavailable"
                                               : "400 Bad Request");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_send(req, page, HTTPD_RESP_USE_STRLEN);
    free(page);
    return err;
}

/* ------------------------------------------------------------------------- */
/* Camera page                                                               */
/* ------------------------------------------------------------------------- */

static esp_err_t handler_index(httpd_req_t *req)
{
    netcfg_t cfg;
    netcfg_load(&cfg);

    char title[NETCFG_NAME_MAX * 6];
    html_escape(cfg.name, title, sizeof(title));

    char idle[24];
    if (cfg.timeout_s == 0) {
        snprintf(idle, sizeof(idle), "%s", "nie");
    } else {
        snprintf(idle, sizeof(idle), "%u s", (unsigned)cfg.timeout_s);
    }

    char *buffer = malloc(INDEX_PAGE_SIZE);
    if (buffer == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "kein Speicher");
    }

    page_t page = {.cursor = buffer, .left = INDEX_PAGE_SIZE, .ok = true};
    page_add(&page, "%s%s &ndash; Kamera%s", WEBUI_HTML_HEAD, title, WEBUI_HTML_STYLE);
    page_add(&page,
             "<header><h1>%s</h1>%s</header><main>"
             "<div class=\"frame\" id=\"frame\"><img id=\"live\" alt=\"Livebild\"></div>"
             "<div class=\"bar\">"
             "<span>Status: <b id=\"state\">Kamera wird gestartet &hellip;</b></span>"
             "<span id=\"meta\"></span><span id=\"info\"></span></div>"
             "<p class=\"note\">Auf das Bild tippen schaltet Vollbild ein und aus "
             "(am PC auch <code>Esc</code> zum Verlassen). Die Kamera wird nur f&uuml;r diese "
             "Seite eingeschaltet und nach %s ohne Betrachter wieder abgeschaltet. "
             "Aufl&ouml;sung, Bildrate und WLAN stehen hinter dem Zahnrad oben rechts.</p>"
             "<script>%s</script></main></body></html>",
             title, WEBUI_GEAR_BUTTON, idle, WEBUI_INDEX_SCRIPT);

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = page.ok ? httpd_resp_send(req, buffer, HTTPD_RESP_USE_STRLEN)
                                  : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                                                        "Seite zu gro&szlig;");
    free(buffer);
    return err;
}

/* ------------------------------------------------------------------------- */
/* Stream and snapshot                                                       */
/* ------------------------------------------------------------------------- */

/*
 * esp_http_server serves every request from a single task.  A handler that
 * streams for minutes would block that task, so /config and /api/status would
 * stay silent until the viewer closes the page.  httpd_req_async_handler_begin()
 * hands the socket over and the rest of the stream runs in its own task: the
 * status line keeps updating, the settings page opens in a second tab, and a
 * second viewer is served.
 */
typedef struct {
    httpd_req_t *req;
    int fps;
} stream_job_t;

static void stream_task(void *argument)
{
    stream_job_t *job = (stream_job_t *)argument;
    httpd_req_t *req = job->req;
    const int fps = job->fps;
    free(job);

    /* Without TCP_NODELAY the small boundary/header writes are held back by
     * Nagle until the next frame is acknowledged, which costs a noticeable
     * amount of time per frame. */
    const int fd = httpd_req_to_sockfd(req);
    if (fd >= 0) {
        const int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    }

    httpd_resp_set_type(req, STREAM_CONTENT_TYPE);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, private");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

    ESP_LOGI(TAG, "stream started (%d B/s, viewer %d)", fps, camera_viewer_count());

    esp_err_t result = ESP_OK;
    int64_t next_frame_us = esp_timer_get_time();
    const int64_t started_us = next_frame_us;
    unsigned frames = 0;
    int empty = 0;

    while (true) {
        camera_fb_t *frame = camera_grab();
        if (frame == NULL) {
            if (++empty > STREAM_MAX_EMPTY_FRAMES) {
                ESP_LOGW(TAG, "no frame from the sensor, ending the stream");
                result = ESP_FAIL;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        empty = 0;

        /* boundary and part header in one write: two small writes per frame
         * would otherwise each wait for an ACK */
        char part[128];
        const int part_length = snprintf(part, sizeof(part), "%s" STREAM_PART, STREAM_BOUNDARY_LINE,
                                         (unsigned)frame->len);

        if ((result = httpd_resp_send_chunk(req, part, part_length)) == ESP_OK) {
            result = httpd_resp_send_chunk(req, (const char *)frame->buf, frame->len);
        }
        camera_give(frame);

        if (result != ESP_OK) {
            break; /* the browser closed the page */
        }
        frames++;

        next_frame_us += 1000000 / fps;
        const int64_t wait_us = next_frame_us - esp_timer_get_time();
        if (wait_us > 0) {
            vTaskDelay(pdMS_TO_TICKS((wait_us + 999) / 1000));
        } else {
            next_frame_us = esp_timer_get_time(); /* fell behind, resynchronise */
        }
    }

    const int64_t duration_us = esp_timer_get_time() - started_us;
    ESP_LOGI(TAG, "stream ended after %u frames in %lld ms", frames,
             (long long)(duration_us / 1000));

    camera_release();
    /* frees the request and gives the socket back to the server */
    httpd_req_async_handler_complete(req);
    vTaskDelete(NULL);
}

static esp_err_t handler_stream(httpd_req_t *req)
{
    if (camera_acquire() != ESP_OK) {
        return send_message(req, 503, "Kamera nicht verf&uuml;gbar",
                            "Der Sensor lie&szlig; sich nicht starten. Die Ursache steht im "
                            "seriellen Log (Kabel am Anschluss &bdquo;COM&ldquo;, 115200 Baud).");
    }

    netcfg_t cfg;
    netcfg_load(&cfg);

    stream_job_t *job = calloc(1, sizeof(*job));
    if (job == NULL) {
        camera_release();
        return send_message(req, 503, "Kein Speicher",
                            "Der Stream konnte nicht gestartet werden. Bitte die Seite neu laden.");
    }
    job->fps = cfg.fps > 0 ? cfg.fps : 10;

    const esp_err_t err = httpd_req_async_handler_begin(req, &job->req);
    if (err != ESP_OK) {
        free(job);
        camera_release();
        return send_message(req, 503, "Stream nicht m&ouml;glich",
                            "Der Server konnte die Verbindung nicht &uuml;bernehmen.");
    }

    if (xTaskCreate(stream_task, "mjpeg", 4096, job, 5, NULL) != pdPASS) {
        camera_release();
        httpd_req_async_handler_complete(job->req);
        free(job);
        return ESP_OK; /* socket already handed over, the connection just ends */
    }

    return ESP_OK;
}

static esp_err_t handler_capture(httpd_req_t *req)
{
    if (camera_acquire() != ESP_OK) {
        return send_message(req, 503, "Kamera nicht verf&uuml;gbar",
                            "Der Sensor lie&szlig; sich nicht starten. Die Ursache steht im "
                            "seriellen Log.");
    }

    const int64_t started_us = esp_timer_get_time();
    const int fd = httpd_req_to_sockfd(req);
    if (fd >= 0) {
        const int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    }

    camera_fb_t *frame = camera_grab();
    if (frame == NULL) {
        camera_release();
        return send_message(req, 503, "Kein Bild",
                            "Der Sensor hat kein Bild geliefert. Bitte erneut versuchen.");
    }

    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_send(req, (const char *)frame->buf, frame->len);

    ESP_LOGI(TAG, "%u byte JPEG in %lld ms%s", (unsigned)frame->len,
             (long long)((esp_timer_get_time() - started_us) / 1000),
             err == ESP_OK ? "" : " (abgebrochen)");

    camera_give(frame);
    camera_release();
    return err;
}

/* ------------------------------------------------------------------------- */
/* Settings page                                                             */
/* ------------------------------------------------------------------------- */

static void add_level_options(page_t *page, const char *name, int value)
{
    page_add(page, "<select id=\"%s\" name=\"%s\">", name, name);
    for (int level = NETCFG_LEVEL_MIN; level <= NETCFG_LEVEL_MAX; level++) {
        page_add(page, "<option value=\"%d\"%s>%+d</option>", level,
                 level == value ? " selected" : "", level);
    }
    page_add(page, "</select>");
}

static esp_err_t handler_config(httpd_req_t *req)
{
    netcfg_t cfg;
    netcfg_load(&cfg);
    refresh_scan(false);

    char title[NETCFG_NAME_MAX * 6];
    char current_ssid[NETCFG_SSID_MAX * 6];
    char temperature[32];
    html_escape(cfg.name, title, sizeof(title));
    html_escape(cfg.ssid, current_ssid, sizeof(current_ssid));
    temperature_text(temperature, sizeof(temperature));

    char *buffer = malloc(CONFIG_PAGE_SIZE);
    if (buffer == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "kein Speicher");
    }

    page_t page = {.cursor = buffer, .left = CONFIG_PAGE_SIZE, .ok = true};
    page_add(&page, "%s%s &ndash; Einstellungen%s", WEBUI_HTML_HEAD, title, WEBUI_HTML_STYLE);
    page_add(&page,
             "<header><a class=\"icon\" href=\"./\" title=\"Zur Kamera\" "
             "aria-label=\"Zur Kamera\">&larr;</a><h1>Einstellungen</h1></header>"
             "<main><form method=\"post\" action=\"config/save\">");

    char hostname[NETCFG_HOSTNAME_MAX * 6];
    char host_escape[NETCFG_HOSTNAME_MAX * 6];
    netcfg_hostname(hostname, sizeof(hostname));
    html_escape(hostname, host_escape, sizeof(host_escape));

    page_add(&page,
             "<fieldset><legend>Ger&auml;t</legend>"
             "<label for=\"name\">Name (erscheint im Browser und im Router)</label>"
             "<input id=\"name\" name=\"name\" type=\"text\" maxlength=\"32\" "
             "autocomplete=\"off\" value=\"%s\">"
             "<label for=\"host\">Netzwerkname f&uuml;r <code>.local</code></label>"
             "<input id=\"host\" name=\"host\" type=\"text\" maxlength=\"32\" "
             "autocapitalize=\"off\" autocorrect=\"off\" autocomplete=\"off\" spellcheck=\"false\" "
             "value=\"%s\">"
             "<p class=\"note\">Erreichbar als <code>http://%s.local/</code>. Nur Buchstaben, "
             "Ziffern und Bindestrich; leer hei&szlig;t: aus dem Namen ableiten. Eine &Auml;nderung "
             "startet das Ger&auml;t neu.</p>"
             "<p class=\"note\">Sensor <code>%s</code> &middot; IP <code>%s</code> &middot; "
             "Chip %s</p></fieldset>",
             title, host_escape, host_escape, camera_sensor_name(), wifi_ip_address(),
             temperature);

    page_add(&page,
             "<fieldset><legend>WLAN</legend><label for=\"ssid\">Netzwerk</label>"
             "<select id=\"ssid\" name=\"ssid\">");
    if (s_ap_count == 0) {
        page_add(&page, "<option value=\"\">kein Netzwerk gefunden</option>");
    }
    for (int i = 0; i < s_ap_count; i++) {
        char escaped[200];
        html_escape(s_ap_list[i].ssid, escaped, sizeof(escaped));
        page_add(&page, "<option value=\"%s\"%s>%s (%d dBm%s)</option>", escaped,
                 strcmp(s_ap_list[i].ssid, cfg.ssid) == 0 ? " selected" : "", escaped,
                 s_ap_list[i].rssi, s_ap_list[i].secured ? ", gesichert" : ", offen");
    }
    page_add(&page,
             "</select>"
             "<label for=\"ssid_manual\">Anderes Netzwerk (Name eintragen, z. B. versteckt)</label>"
             "<input id=\"ssid_manual\" name=\"ssid_manual\" type=\"text\" maxlength=\"32\" "
             "autocapitalize=\"off\" autocorrect=\"off\" autocomplete=\"off\" "
             "placeholder=\"leer lassen = Liste\">"
             "<label for=\"password\">Passwort (leer = gespeichertes behalten)</label>"
             "<input id=\"password\" name=\"password\" type=\"password\" maxlength=\"63\" "
             "autocomplete=\"off\">"
             "<p class=\"note\">Gespeichert: <code>%s</code>. "
             "<a href=\"config/scan\">Netzwerke neu suchen</a></p></fieldset>",
             current_ssid);

    page_add(&page, "<fieldset><legend>Bild</legend><label for=\"framesize\">Aufl&ouml;sung</label>"
                    "<select id=\"framesize\" name=\"framesize\">");
    size_t framesizes = 0;
    const camera_framesize_t *sizes = camera_framesizes(&framesizes);
    for (size_t i = 0; i < framesizes; i++) {
        page_add(&page, "<option value=\"%u\"%s>%s</option>", (unsigned)i,
                 i == cfg.framesize ? " selected" : "", sizes[i].label);
    }
    page_add(&page,
             "</select>"
             "<label for=\"quality\">JPEG-Qualit&auml;t (%d = beste, %d = kleinste Dateien)</label>"
             "<input id=\"quality\" name=\"quality\" type=\"number\" min=\"%d\" max=\"%d\" "
             "step=\"1\" value=\"%u\">"
             "<label for=\"fps\">Bilder pro Sekunde (%d&ndash;%d)</label>"
             "<input id=\"fps\" name=\"fps\" type=\"number\" min=\"%d\" max=\"%d\" step=\"1\" "
             "value=\"%u\"></fieldset>",
             NETCFG_QUALITY_MIN, NETCFG_QUALITY_MAX, NETCFG_QUALITY_MIN, NETCFG_QUALITY_MAX,
             (unsigned)cfg.quality, NETCFG_FPS_MIN, NETCFG_FPS_MAX, NETCFG_FPS_MIN,
             NETCFG_FPS_MAX, (unsigned)cfg.fps);

    page_add(&page, "<fieldset><legend>Ausrichtung und Bildregler</legend>"
                    /* Marks that the checkbox values below really come from the
                     * form.  Without it a request that omits the fields (a
                     * script, an old page) would silently switch them off. */
                    "<input type=\"hidden\" name=\"picture_form\" value=\"1\">"
                    "<label class=\"chk\"><input type=\"checkbox\" name=\"hflip\" value=\"1\"%s> "
                    "Horizontal spiegeln</label>"
                    "<label class=\"chk\"><input type=\"checkbox\" name=\"vflip\" value=\"1\"%s> "
                    "Vertikal spiegeln</label>"
                    "<label for=\"brightness\">Helligkeit</label>",
             cfg.hflip ? " checked" : "", cfg.vflip ? " checked" : "");
    add_level_options(&page, "brightness", cfg.brightness);
    page_add(&page, "<label for=\"contrast\">Kontrast</label>");
    add_level_options(&page, "contrast", cfg.contrast);
    page_add(&page, "<label for=\"saturation\">S&auml;ttigung</label>");
    add_level_options(&page, "saturation", cfg.saturation);
    page_add(&page, "</fieldset>");

    page_add(&page,
             "<fieldset><legend>Energie und Temperatur</legend>"
             "<label for=\"timeout\">Kamera abschalten nach Sekunden ohne Zugriff "
             "(0 = nie)</label>"
             "<input id=\"timeout\" name=\"timeout\" type=\"number\" min=\"0\" max=\"%d\" "
             "step=\"1\" value=\"%u\">"
             "<p class=\"note\">Die Kamera wird beim &Ouml;ffnen der Kameraseite eingeschaltet "
             "und nach dieser Zeit ohne Betrachter wieder abgeschaltet. Das ist der wichtigste "
             "Hebel gegen die Erw&auml;rmung. Chip-Temperatur jetzt: %s.</p>"
#if BOARD_LAMP_GPIO >= 0
             "<label class=\"chk\"><input type=\"checkbox\" name=\"lamp\" value=\"1\"%s> "
             "Beleuchtung an GPIO%d einschalten, solange der Sensor l&auml;uft</label>"
             "<p class=\"note\">Die Beleuchtung folgt dem Sensor: an beim ersten Betrachter, "
             "aus mit der Abschaltung oben.</p>"
#endif
             "</fieldset>",
             NETCFG_TIMEOUT_MAX, (unsigned)cfg.timeout_s, temperature
#if BOARD_LAMP_GPIO >= 0
             ,
             cfg.lamp ? " checked" : "", BOARD_LAMP_GPIO
#endif
    );

    if (wifi_ap_active()) {
        page_add(&page,
                 "<p class=\"note warn\">Es ist kein Heimnetz verbunden. Der Einrichtungs-"
                 "Zugangspunkt <code>%s</code> ist aktiv, die Seiten sind unter "
                 "<code>http://%s/</code> erreichbar.</p>",
                 netcfg_ap_ssid(), wifi_ap_ip_address());
    }

    page_add(&page,
             "<div class=\"row\"><button class=\"cancel\" type=\"submit\" "
             "formaction=\"config/cancel\" formnovalidate>Abbrechen</button>"
             "<button class=\"save\" type=\"submit\">Speichern</button></div>"
             "</form></main></body></html>");

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = page.ok ? httpd_resp_send(req, buffer, HTTPD_RESP_USE_STRLEN)
                                  : httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                                                        "Seite zu gro&szlig;");
    free(buffer);
    return err;
}

static esp_err_t handler_config_scan(httpd_req_t *req)
{
    ESP_LOGI(TAG, "fresh network scan requested");
    refresh_scan(true);

    /* relative to the request, so a proxy mount point keeps working */
    char target[48];
    char root[32];
    root_reference(req->uri, root, sizeof(root));
    snprintf(target, sizeof(target), "%sconfig", root);

    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", target);
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t handler_config_cancel(httpd_req_t *req)
{
    char root[32];
    root_reference(req->uri, root, sizeof(root));

    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", root);
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t handler_config_save(httpd_req_t *req)
{
    char body[1024];
    if (receive_body(req, body, sizeof(body) - 1) <= 0) {
        return send_message(req, 400, "Nichts empfangen",
                            "Das Formular war leer. Bitte erneut versuchen.");
    }

    netcfg_t current;
    netcfg_load(&current);
    netcfg_t next = current;

    char raw[NETCFG_PASSWORD_MAX + 8];
    int number = 0;

    /* device name: an empty field keeps the current name */
    if (form_value(body, "name", raw, sizeof(raw)) && raw[0] != '\0') {
        if (strlen(raw) > NETCFG_NAME_MAX) {
            return send_message(req, 400, "Ger&auml;tename zu lang",
                                "Der Name hat h&ouml;chstens 32 Zeichen.");
        }
        snprintf(next.name, sizeof(next.name), "%.*s", NETCFG_NAME_MAX, raw);
    }

    /* network name (mDNS/DHCP): lower case ASCII, digits and "-", no leading or
     * trailing "-".  An empty field falls back to the device name. */
    if (form_value(body, "host", raw, sizeof(raw))) {
        char host[NETCFG_HOSTNAME_MAX + 1];
        size_t used = 0;
        bool ok = true;
        for (size_t i = 0; raw[i] != '\0' && ok; i++) {
            char c = raw[i];
            if (c >= 'A' && c <= 'Z') {
                c = (char)(c | 0x20);
            }
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
                ok = false;
            } else if (used < NETCFG_HOSTNAME_MAX) {
                host[used++] = c;
            } else {
                ok = false; /* longer than 32 characters */
            }
        }
        host[used] = '\0';
        if (!ok || host[0] == '-' || (used > 0 && host[used - 1] == '-')) {
            return send_message(req, 400, "Netzwerkname ung&uuml;ltig",
                                "Erlaubt sind Buchstaben, Ziffern und der Bindestrich "
                                "(nicht am Anfang oder Ende), h&ouml;chstens 32 Zeichen.");
        }
        snprintf(next.hostname, sizeof(next.hostname), "%s", host);
    }

    /* the free text field wins over the list - it is the way to reach a hidden
     * network, and the list may be out of date */
    const bool manual = form_value(body, "ssid_manual", raw, sizeof(raw)) && raw[0] != '\0';
    if (!manual && !form_value(body, "ssid", raw, sizeof(raw))) {
        raw[0] = '\0';
    }
    if (raw[0] == '\0') {
        /* nothing picked, for example because the scan found no network: keep
         * the stored one so the other fields can still be saved */
        if (current.ssid[0] == '\0') {
            return send_message(req, 400, "Kein Netzwerk gew&auml;hlt",
                                "Bitte ein Netzwerk aus der Liste w&auml;hlen oder den Namen "
                                "eintragen.");
        }
    } else {
        if (strlen(raw) > NETCFG_SSID_MAX) {
            return send_message(req, 400, "Netzwerkname zu lang",
                                "Ein WLAN-Name hat h&ouml;chstens 32 Zeichen.");
        }
        snprintf(next.ssid, sizeof(next.ssid), "%.*s", NETCFG_SSID_MAX, raw);
    }

    if (form_value(body, "password", raw, sizeof(raw))) {
        const size_t length = strlen(raw);
        if (length > 0 && length < 8) {
            return send_message(req, 400, "Passwort zu kurz",
                                "Ein WPA2-Passwort hat mindestens 8 Zeichen. F&uuml;r ein "
                                "offenes Netzwerk das Feld leer lassen.");
        }
        if (length >= NETCFG_PASSWORD_MAX) {
            return send_message(req, 400, "Passwort zu lang",
                                "Ein WLAN-Passwort hat h&ouml;chstens 63 Zeichen.");
        }
        /* The field always starts empty.  On an unchanged network that means
         * "keep the stored password", otherwise changing only the picture
         * settings would cut the connection. */
        const bool ssid_changed = strcmp(next.ssid, current.ssid) != 0;
        if (length == 0 && !ssid_changed && current.password[0] != '\0') {
            ESP_LOGI(TAG, "password empty on an unchanged network, keeping the stored one");
        } else {
            snprintf(next.password, sizeof(next.password), "%.*s", NETCFG_PASSWORD_MAX, raw);
        }
    }

    size_t framesizes = 0;
    camera_framesizes(&framesizes);
    if (form_value(body, "framesize", raw, sizeof(raw)) && parse_int(raw, &number)) {
        if (number < 0 || (size_t)number >= framesizes) {
            return send_message(req, 400, "Aufl&ouml;sung ung&uuml;ltig",
                                "Bitte eine Aufl&ouml;sung aus der Liste w&auml;hlen.");
        }
        next.framesize = (uint8_t)number;
    }

    if (form_value(body, "quality", raw, sizeof(raw)) && parse_int(raw, &number)) {
        if (number < NETCFG_QUALITY_MIN || number > NETCFG_QUALITY_MAX) {
            return send_message(req, 400, "Qualit&auml;t ung&uuml;ltig",
                                "Erlaubt sind 6 bis 40.");
        }
        next.quality = (uint8_t)number;
    }

    if (form_value(body, "fps", raw, sizeof(raw)) && parse_int(raw, &number)) {
        if (number < NETCFG_FPS_MIN || number > NETCFG_FPS_MAX) {
            return send_message(req, 400, "Bildrate ung&uuml;ltig",
                                "Erlaubt sind 1 bis 20 Bilder pro Sekunde.");
        }
        next.fps = (uint8_t)number;
    }

    if (form_value(body, "timeout", raw, sizeof(raw)) && parse_int(raw, &number)) {
        if (number < 0 || number > NETCFG_TIMEOUT_MAX) {
            return send_message(req, 400, "Abschaltzeit ung&uuml;ltig",
                                "Erlaubt sind 0 bis 600 Sekunden (0 = nie abschalten).");
        }
        next.timeout_s = (uint16_t)number;
    }

    static const char *const levels[] = {"brightness", "contrast", "saturation"};
    int8_t *targets[] = {&next.brightness, &next.contrast, &next.saturation};
    for (size_t i = 0; i < sizeof(levels) / sizeof(levels[0]); i++) {
        if (form_value(body, levels[i], raw, sizeof(raw)) && parse_int(raw, &number)) {
            if (number < NETCFG_LEVEL_MIN || number > NETCFG_LEVEL_MAX) {
                return send_message(req, 400, "Bildregler ung&uuml;ltig",
                                    "Erlaubt sind Werte von -2 bis +2.");
            }
            *targets[i] = (int8_t)number;
        }
    }

    /* checkboxes are only sent when they are ticked.  The hidden marker tells
     * "the form was submitted" apart from "this request does not speak about
     * them", so a script that only changes the name cannot switch the lamp or
     * the mirroring off by accident. */
    if (form_value(body, "picture_form", raw, sizeof(raw))) {
        next.hflip = form_value(body, "hflip", raw, sizeof(raw)) && raw[0] != '\0';
        next.vflip = form_value(body, "vflip", raw, sizeof(raw)) && raw[0] != '\0';
#if BOARD_LAMP_GPIO >= 0
        next.lamp = form_value(body, "lamp", raw, sizeof(raw)) && raw[0] != '\0';
#endif
    }

    const bool network_changed =
        strcmp(next.ssid, current.ssid) != 0 || strcmp(next.password, current.password) != 0 ||
        strcmp(next.hostname, current.hostname) != 0;
    const bool picture_changed =
        next.framesize != current.framesize || next.quality != current.quality ||
        next.brightness != current.brightness || next.contrast != current.contrast ||
        next.saturation != current.saturation || next.hflip != current.hflip ||
        next.vflip != current.vflip;

    if (netcfg_save(&next) != ESP_OK) {
        return send_message(req, 400, "Speichern fehlgeschlagen",
                            "Die Einstellungen konnten nicht abgelegt werden.");
    }

    if (picture_changed) {
        camera_apply_settings();
    }

    /* The lamp follows the sensor; a change here has to take effect at once,
     * not only with the next viewer. */
    if (next.lamp != current.lamp) {
        if (next.lamp && camera_is_active()) {
            lamp_on();
        } else if (!next.lamp) {
            lamp_off();
        }
    }

    if (network_changed) {
        char host[NETCFG_HOSTNAME_MAX + 1];
        netcfg_hostname(host, sizeof(host));
        schedule_restart();
        ESP_LOGI(TAG, "network settings changed (\"%s\", %s.local), restarting", next.ssid, host);

        static char detail[256];
        snprintf(detail, sizeof(detail),                 "Das Ger&auml;t startet jetzt neu und ist danach unter "
                 "<code>http://%s.local/</code> erreichbar. Diese Seite kann geschlossen "
                 "werden.",
                 host);
        return send_message(req, 200, "Gespeichert", detail);
    }

    ESP_LOGI(TAG, "settings stored (no restart needed)");
    return send_message(req, 200, "Gespeichert",
                        "Die Einstellungen gelten sofort. Diese Seite kann geschlossen "
                        "werden.");
}

/* ------------------------------------------------------------------------- */
/* Status                                                                    */
/* ------------------------------------------------------------------------- */

static esp_err_t handler_status(httpd_req_t *req)
{
    netcfg_t cfg;
    netcfg_load(&cfg);

    char name[NETCFG_NAME_MAX * 6];
    char ssid[NETCFG_SSID_MAX * 6];
    json_escape(cfg.name, name, sizeof(name));
    json_escape(cfg.ssid, ssid, sizeof(ssid));

    char temperature[16] = "null";
    float celsius = 0.0f;
    if (thermal_read(&celsius)) {
        snprintf(temperature, sizeof(temperature), "%.1f", celsius);
    }

    /* Room for the longest name/SSID pair (escaped) plus all counters; a
     * truncated buffer would silently produce invalid JSON. */
    char json[1024];
    snprintf(json, sizeof(json),
             "{\"name\":\"%s\",\"ip\":\"%s\",\"ssid\":\"%s\",\"rssi\":%d,"
             "\"uptime_s\":%lld,\"temp_c\":%s,\"free_heap\":%u,\"free_psram\":%u,"
             "\"ap\":%s,\"capture\":\"capture\","
             "\"lamp\":{\"enabled\":%s,\"on\":%s,\"pin\":%d},"
             "\"camera\":{\"active\":%s,\"sensor\":\"%s\",\"framesize\":\"%s\",\"quality\":%u,"
             "\"fps\":%u,\"timeout_s\":%u,\"viewers\":%d}}",
             name, wifi_ap_active() ? wifi_ap_ip_address() : wifi_ip_address(), ssid, wifi_rssi(),
             (long long)(esp_timer_get_time() / 1000000), temperature,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), wifi_ap_active() ? "true" : "false",
             cfg.lamp ? "true" : "false", lamp_is_on() ? "true" : "false", lamp_read_level(),
             camera_is_active() ? "true" : "false", camera_sensor_name(),
             camera_framesizes(NULL)[cfg.framesize].label, (unsigned)cfg.quality, (unsigned)cfg.fps,
             (unsigned)cfg.timeout_s, camera_viewer_count());

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

/* ------------------------------------------------------------------------- */
/* Connectivity checks                                                       */
/* ------------------------------------------------------------------------- */

/* Answer the checks of the operating systems as "everything is fine".
 * Otherwise the phone marks the access point as "no internet" and moves its
 * traffic to mobile data, which makes the settings page unreachable. */
static esp_err_t handler_no_content(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t handler_apple_success(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req,
                           "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>",
                           HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handler_ncsi(httpd_req_t *req)
{
    const bool ncsi = strcmp(req->uri, "/ncsi.txt") == 0;
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, ncsi ? "Microsoft NCSI" : "Microsoft Connect Test",
                           HTTPD_RESP_USE_STRLEN);
}

/* Every other path leads to the camera page, so any address the user types
 * ends up in the right place. */
static esp_err_t handler_captive(httpd_req_t *req)
{
    ESP_LOGD(TAG, "%s %s -> redirect", req->method == HTTP_POST ? "POST" : "GET", req->uri);
    char root[32];
    root_reference(req->uri, root, sizeof(root));

    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", root);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, NULL, 0);
}

/* ------------------------------------------------------------------------- */
/* Server                                                                    */
/* ------------------------------------------------------------------------- */

esp_err_t webserver_start(void)
{
    if (s_server != NULL) {
        return ESP_OK;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.stack_size = 6144;
    /* Every viewer of /stream keeps one socket for minutes, plus the settings
     * page and the status requests next to it.  A limit that is too low makes
     * the second viewer wait silently until the first one closes the page. */
    config.max_open_sockets = 7;
    config.backlog_conn = 5;
    config.lru_purge_enable = true;
    config.max_uri_handlers = 16;
    config.recv_wait_timeout = 10;
    config.send_wait_timeout = 10;
    /* required for the wildcard handlers below: without it the server only
     * compares strings and answers 404 to every unknown path */
    config.uri_match_fn = httpd_uri_match_wildcard;

    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start: %s", esp_err_to_name(err));
        s_server = NULL;
        return err;
    }

    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = handler_index},
        {.uri = "/stream", .method = HTTP_GET, .handler = handler_stream},
        {.uri = "/capture", .method = HTTP_GET, .handler = handler_capture},
        {.uri = "/config", .method = HTTP_GET, .handler = handler_config},
        {.uri = "/config/scan", .method = HTTP_GET, .handler = handler_config_scan},
        {.uri = "/config/save", .method = HTTP_POST, .handler = handler_config_save},
        {.uri = "/config/cancel", .method = HTTP_POST, .handler = handler_config_cancel},
        {.uri = "/api/status", .method = HTTP_GET, .handler = handler_status},
        /* connectivity checks: answer as if the internet worked */
        {.uri = "/generate_204", .method = HTTP_GET, .handler = handler_no_content},
        {.uri = "/gen_204", .method = HTTP_GET, .handler = handler_no_content},
        {.uri = "/hotspot-detect.html", .method = HTTP_GET, .handler = handler_apple_success},
        {.uri = "/library/test/success.html", .method = HTTP_GET,
         .handler = handler_apple_success},
        {.uri = "/connecttest.txt", .method = HTTP_GET, .handler = handler_ncsi},
        {.uri = "/ncsi.txt", .method = HTTP_GET, .handler = handler_ncsi},
        /* everything else: back to the camera page */
        {.uri = "/*", .method = HTTP_GET, .handler = handler_captive},
        {.uri = "/*", .method = HTTP_POST, .handler = handler_captive},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        err = httpd_register_uri_handler(s_server, &uris[i]);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "registering %s failed: %s", uris[i].uri, esp_err_to_name(err));
            httpd_stop(s_server);
            s_server = NULL;
            return err;
        }
    }

    ESP_LOGI(TAG, "camera page at http://%s/",
             wifi_ap_active() ? wifi_ap_ip_address() : wifi_ip_address());
    ESP_LOGI(TAG, "heap: %u bytes free, largest block %u bytes",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DEFAULT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT));
    return ESP_OK;
}

void webserver_stop(void)
{
    if (s_server == NULL) {
        return;
    }
    httpd_stop(s_server);
    s_server = NULL;
    ESP_LOGI(TAG, "web server stopped");
}
