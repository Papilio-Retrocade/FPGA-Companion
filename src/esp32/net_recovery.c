/*
 * net_recovery.c - Minimal network recovery/ROM-load HTTP server
 *
 * See net_recovery.h for what this replaces and why. No JTAG/SPI-flash
 * access happens here at all, so there's no mutex/busy-check needed (unlike
 * the old ota_server.c, which shared the FPGA SPI bridge with JTAG
 * programming).
 */

#include "sdkconfig.h"

#if defined(CONFIG_WIFI_LOG_ENABLE) && defined(CONFIG_NET_RECOVERY_ENABLE)

#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <inttypes.h>
#include <ctype.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_system.h"
#include "esp_partition.h"

#include "net_recovery.h"
#include "../sdc.h"
#include "../osd.h"
#include "../hid.h"
#include "../sysctrl.h"  /* core_id, CORE_ID_C64 */
#include "../config.h"   /* cfg: the running core's menu name and version */

static const char *TAG = "net_recovery";

/* =========================================================================
 * CORS / Private Network Access support (same pattern the old ota_server.c
 * used) -- lets a browser-hosted page (e.g. papilioworks.com/flash) call
 * these endpoints directly via fetch() from a different origin.
 * ========================================================================= */

static void add_cors_headers(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", CONFIG_NET_RECOVERY_CORS_ALLOW_ORIGIN);
    httpd_resp_set_hdr(req, "Access-Control-Allow-Private-Network", "true");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "POST, GET, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type, Content-Length");
}

static esp_err_t net_recovery_send_err_impl(httpd_req_t *req, httpd_err_code_t error, const char *msg)
{
    add_cors_headers(req);
    return httpd_resp_send_err(req, error, msg);
}

static esp_err_t net_recovery_send_str_impl(httpd_req_t *req, const char *msg)
{
    add_cors_headers(req);
    return httpd_resp_sendstr(req, msg);
}

#define httpd_resp_send_err(req, error, msg) net_recovery_send_err_impl(req, error, msg)
#define httpd_resp_sendstr(req, msg)         net_recovery_send_str_impl(req, msg)

/* 503 Service Unavailable helper -- httpd_err_code_t has no 503 constant */
static esp_err_t send_service_unavailable(httpd_req_t *req, const char *msg)
{
    add_cors_headers(req);
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_send(req, msg, strlen(msg));
    return ESP_FAIL;
}

/* Generic OPTIONS preflight handler, shared by every POST endpoint below. */
static esp_err_t handle_options_preflight(httpd_req_t *req)
{
    add_cors_headers(req);
    httpd_resp_set_status(req, "204 No Content");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

/* =========================================================================
 * GET / — status page
 * ========================================================================= */

/* Name for the PAPILIO_CORE line: the core's menu XML name if it has one,
 * else the name of Companion's built-in menu for its core ID. Quotes and line
 * breaks are replaced so the line stays one line the Loader can parse. */
static void status_core_field(char *out, size_t len, const char *text)
{
    size_t i = 0;
    for (; text && text[i] && i + 1 < len; i++) {
        char c = text[i];
        out[i] = (c == '"' || c == '\r' || c == '\n') ? '_' : c;
    }
    out[i] = '\0';
}

static const char *builtin_core_name(unsigned id)
{
    static const char *names[] = {
        "unknown", "Atari ST", "C64", "VIC-20", "Amiga", "Atari 2600", "SNES", "NES"
    };
    return id < sizeof(names) / sizeof(names[0]) ? names[id] : "unknown";
}

static esp_err_t handle_status(httpd_req_t *req)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_app_desc_t  *app     = esp_app_get_description();

    char core_name[48], core_version[32];
    status_core_field(core_name, sizeof(core_name),
                      (cfg && cfg->name) ? cfg->name : builtin_core_name(core_id));
    status_core_field(core_version, sizeof(core_version),
                      (cfg && cfg->version_str) ? cfg->version_str : "unknown");

    char buf[1664];
    int n = snprintf(buf, sizeof(buf),
        "FPGA Companion - Network Recovery\r\n"
        "==================================\r\n"
        "PAPILIO_APP name=fpga_companion version=%s\r\n"
        "Running partition : %s\r\n"
        "Firmware version  : %s\r\n"
        "Build date        : %s %s\r\n"
        "\r\n"
        "Firmware/FPGA updates are handled by papilio-esp-bootloader now.\r\n"
        "\r\n"
        "  Reboot into the loader:\r\n"
        "    curl -X POST http://<device-ip>:%d/goto-loader\r\n"
        "\r\n"
        "  Load a ROM/cart/disk image onto the SD card and hot-insert it:\r\n"
        "    curl -X POST \"http://<device-ip>:%d/rom-load?name=game.a26\" --data-binary @game.a26\r\n"
        "    (C64: .d64/.g64 go to the floppy and LOAD\"*\",8,1 + RUN are typed; .prg is\r\n"
        "     loaded into memory and RUN typed; .crt starts by itself. &run=0 types nothing)\r\n"
        "\r\n"
        "  Type keys / drive the OSD (network keyboard):\r\n"
        "    curl -X POST http://<device-ip>:%d/type --data-binary \"{show}{down}{select}\"\r\n"
        "    tokens: {osd} {show} {hide} {up} {down} {left} {right} {pgup} {pgdn} {select} {enter} {space}\r\n"
        "  Upload into a core's own folder, /roms/<dir>/:\r\n"
        "    curl -X POST \"http://<device-ip>:%d/rom-load?name=game.sfc&dir=snes\" --data-binary @game.sfc\r\n"
        "  Is a file on the card? GET /rom-exists?dir=amiga&name=kick.rom\r\n"
        "PAPILIO_CORE id=0x%02x name=\"%s\" version=\"%s\"\r\n"
        "PAPILIO_FEATURES rom-load type core-info rom-dir rom-exists\r\n",
        app->version,
        running ? running->label : "unknown",
        app->version,
        app->date, app->time,
        CONFIG_NET_RECOVERY_PORT,
        CONFIG_NET_RECOVERY_PORT,
        CONFIG_NET_RECOVERY_PORT,
        CONFIG_NET_RECOVERY_PORT,
        (unsigned)core_id, core_name, core_version);

    if (n < 0 || (size_t)n >= sizeof(buf)) {
        ESP_LOGE(TAG, "Failed to format network recovery status");
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Status unavailable");
    }

    add_cors_headers(req);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_send(req, buf, n);
    return ESP_OK;
}

/* =========================================================================
 * POST /goto-loader
 *
 * Sets the boot partition to the "factory" slot (papilio-esp-bootloader)
 * and reboots into it. Lets host tooling recover/re-provision the device
 * over the network without needing physical BOOT-button/USB access.
 * ========================================================================= */

static esp_err_t handle_goto_loader(httpd_req_t *req)
{
    const esp_partition_t *factory = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
    if (!factory) {
        return net_recovery_send_err_impl(req, HTTPD_500_INTERNAL_SERVER_ERROR,
            "No factory (loader) partition found on this board's partition table");
    }

    esp_err_t err = esp_ota_set_boot_partition(factory);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition(factory) failed: %s", esp_err_to_name(err));
        return net_recovery_send_err_impl(req, HTTPD_500_INTERNAL_SERVER_ERROR,
            "Failed to set boot partition to factory");
    }

    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, "Rebooting into papilio-esp-bootloader...\r\n");

    ESP_LOGW(TAG, "POST /goto-loader - rebooting into factory partition");
    vTaskDelay(pdMS_TO_TICKS(300));  /* let the response flush before reboot */
    esp_restart();
    return ESP_OK;  /* unreachable */
}

/* =========================================================================
 * POST /rom-load?name=<filename>[&location=root|roms][&insert=0]
 *
 * Uploads a ROM/cart/disk image to /roms/<filename> by default, or to the
 * SD-card root when location=root, then optionally hot-inserts it via
 * sdc_image_open() -- exactly what the OSD file browser does when a user
 * picks a file. Works on every core that reads images from the SD card. Pass
 * ?insert=0 to upload without mounting.
 *
 * Images go into drive 0, except on the C64 core, where the extension picks
 * the core's slot (.d64/.g64 floppy, .crt cartridge, .prg program) and the
 * game is started: LOAD"*",8,1 + RUN for a disk, RUN for a program, nothing
 * for a cartridge (it starts itself). Pass ?run=0 to type nothing.
 *
 * Usage:
 *   curl -X POST "http://<device-ip>:3232/rom-load?name=frogger.a26" --data-binary @frogger.a26
 *   curl -X POST "http://<device-ip>:3232/rom-load?name=a2600crt.bin&location=root" --data-binary @a2600crt.bin
 * ========================================================================= */

#define ROM_LOAD_DRIVE    0             /* cartridge/ROM slot for A2600/NES/SNES */
#define ROM_DIR_MAX       16            /* longest ?dir= sub-folder name under /roms */

/* C64Nano image slots, as numbered by the core (loader_sd_card.sv):
 * 0 c1541 floppy, 1 CRT, 2 PRG, 3 BIN, 4 TAP, 5 FLT */
#define C64_DRIVE_FLOPPY  0
#define C64_DRIVE_CRT     1
#define C64_DRIVE_PRG     2

typedef enum { ROM_KIND_OTHER, ROM_KIND_C64_DISK, ROM_KIND_C64_PRG, ROM_KIND_C64_CRT } rom_kind_t;

static rom_kind_t rom_load_kind(const char *name)
{
    if (core_id != CORE_ID_C64) return ROM_KIND_OTHER;
    const char *ext = strrchr(name, '.');
    if (!ext) return ROM_KIND_OTHER;
    if (!strcasecmp(ext, ".d64") || !strcasecmp(ext, ".g64")) return ROM_KIND_C64_DISK;
    if (!strcasecmp(ext, ".prg")) return ROM_KIND_C64_PRG;
    if (!strcasecmp(ext, ".crt")) return ROM_KIND_C64_CRT;
    return ROM_KIND_OTHER;
}

static int rom_load_drive(rom_kind_t kind)
{
    switch (kind) {
    case ROM_KIND_C64_PRG: return C64_DRIVE_PRG;
    case ROM_KIND_C64_CRT: return C64_DRIVE_CRT;
    case ROM_KIND_C64_DISK: return C64_DRIVE_FLOPPY;
    default: return ROM_LOAD_DRIVE;
    }
}

/* -------------------------------------------------------------------------
 * C64 auto-run. Keys typed while the C64 is loading are lost, so RUN is only
 * typed once the core's drive has gone quiet: its SD sector requests (counted
 * by sdc_get_read_count()) must have started and then stopped. The quiet
 * window adapts to the load: twice the longest gap seen between reads (the
 * drive ROM's speed sets the gap), at least AUTORUN_QUIET_MIN_MS and at most
 * AUTORUN_QUIET_MAX_MS. Runs in its own task so the HTTP reply returns at once.
 * ------------------------------------------------------------------------- */

#define AUTORUN_POLL_MS        100
#define AUTORUN_START_MS       15000   /* reads must start within this */
#define AUTORUN_LIMIT_MS       300000  /* give up on a load longer than this */
#define AUTORUN_QUIET_MIN_MS   1500
#define AUTORUN_QUIET_MAX_MS   8000

typedef struct {
    rom_kind_t kind;
    int        drive;
    unsigned long reads_before;  /* read count before the insert */
} autorun_job_t;

static volatile bool autorun_busy = false;

static void autorun_task(void *arg)
{
    autorun_job_t job = *(autorun_job_t *)arg;
    free(arg);

    if (job.kind == ROM_KIND_C64_DISK) {
        vTaskDelay(pdMS_TO_TICKS(300));  /* let the core settle after insert */
        ESP_LOGI(TAG, "NETKBD: auto-type LOAD\"*\",8,1");
        hid_type_string("LOAD\"*\",8,1\r");
        /* The drive reads a few sectors as soon as a disk is inserted; only
         * count the reads the LOAD itself causes. */
        job.reads_before = sdc_get_read_count(job.drive);
    }

    unsigned long last = job.reads_before;
    int  elapsed = 0, since_read = 0, longest_gap = 0;
    bool started = false;
    const char *outcome = NULL;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(AUTORUN_POLL_MS));
        elapsed += AUTORUN_POLL_MS;
        unsigned long now = sdc_get_read_count(job.drive);
        if (now != last) {
            if (started && since_read > longest_gap) longest_gap = since_read;
            started = true;
            since_read = 0;
            last = now;
        } else {
            since_read += AUTORUN_POLL_MS;
        }

        int quiet = 2 * longest_gap;
        if (quiet < AUTORUN_QUIET_MIN_MS) quiet = AUTORUN_QUIET_MIN_MS;
        if (quiet > AUTORUN_QUIET_MAX_MS) quiet = AUTORUN_QUIET_MAX_MS;

        if (started && since_read >= quiet) break;
        if (!started && elapsed >= AUTORUN_START_MS) { outcome = "drive never started reading"; break; }
        if (elapsed >= AUTORUN_LIMIT_MS) { outcome = "load still running at time limit"; break; }
    }

    if (!outcome && osd_is_visible())
        outcome = "OSD is open";

    if (outcome) {
        ESP_LOGW(TAG, "auto-run: RUN not typed (%s, %d ms, %lu reads)",
                 outcome, elapsed, last - job.reads_before);
    } else {
        ESP_LOGI(TAG, "NETKBD: auto-type RUN (drive %d quiet; %lu reads, longest gap %d ms, %d ms)",
                 job.drive, last - job.reads_before, longest_gap, elapsed);
        hid_type_string("RUN\r");
    }

    autorun_busy = false;
    vTaskDelete(NULL);
}

/* Returns true if the auto-run task was started. */
static bool autorun_start(rom_kind_t kind, int drive, unsigned long reads_before)
{
    if (autorun_busy) {
        ESP_LOGW(TAG, "auto-run already in progress; not starting another");
        return false;
    }
    autorun_job_t *job = malloc(sizeof(*job));
    if (!job) return false;
    job->kind = kind;
    job->drive = drive;
    job->reads_before = reads_before;
    autorun_busy = true;
    if (xTaskCreate(autorun_task, "c64_autorun", 4096, job, 5, NULL) != pdPASS) {
        free(job);
        autorun_busy = false;
        ESP_LOGE(TAG, "auto-run task create failed");
        return false;
    }
    return true;
}
#define ROM_LOAD_DIR      CARD_MOUNTPOINT "/roms"
#define ROM_LOAD_RECV_BUF 4096

/* Reject path separators/traversal -- caller must supply a bare filename */
/* Undo URL encoding in a query value, in place: "+" becomes a space and
 * "%XX" the byte it names. httpd_query_key_value() returns values still
 * encoded, so "Super+Mario+Bros.+%28World%29.nes" used to become the file
 * name on the SD card. Decoded before the name/dir safety checks, so an
 * encoded "/" or ".." is still refused. */
static void url_decode_in_place(char *s)
{
    char *out = s;
    for (char *in = s; *in; in++) {
        if (*in == '+') {
            *out++ = ' ';
        } else if (*in == '%' && isxdigit((unsigned char)in[1]) && isxdigit((unsigned char)in[2])) {
            char hex[3] = { in[1], in[2], 0 };
            *out++ = (char)strtol(hex, NULL, 16);
            in += 2;
        } else {
            *out++ = *in;
        }
    }
    *out = '\0';
}

static bool rom_load_name_is_safe(const char *name)
{
    if (!name || !*name) return false;
    if (strchr(name, '/') || strchr(name, '\\')) return false;
    if (strstr(name, "..")) return false;
    if (!strchr(name, '.')) return false;  /* require an extension */
    if (strlen(name) >= FF_LFN_BUF) return false;
    return true;
}

/* A /roms sub-folder name from ?dir=: 1-16 of a-z 0-9 - _ (no dots, no
 * slashes), so it can never leave /roms. */
static bool rom_dir_is_safe(const char *dir)
{
    size_t n = strlen(dir);
    if (n == 0 || n > ROM_DIR_MAX) return false;
    for (size_t i = 0; i < n; i++) {
        char c = dir[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    }
    return true;
}

/* -------------------------------------------------------------------------
 * GET /rom-exists?dir=amiga&name=kick.rom -- 200 "yes <bytes>" when the file
 * is on the card in /roms/<dir>/ (or /roms/ without dir), 404 "no" when it
 * isn't. Lets the Loader check a core's BIOS file before uploading a game.
 * ------------------------------------------------------------------------- */
static esp_err_t handle_rom_exists(httpd_req_t *req)
{
    char query[128]       = {0};
    char name[FF_LFN_BUF] = {0};
    char dir[ROM_DIR_MAX + 1] = {0};

    add_cors_headers(req);
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "name", name, sizeof(name)) != ESP_OK ||
        (url_decode_in_place(name), !rom_load_name_is_safe(name))) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing or invalid ?name=");
        return ESP_FAIL;
    }
    esp_err_t dir_result = httpd_query_key_value(query, "dir", dir, sizeof(dir));
    if ((dir_result == ESP_OK && !rom_dir_is_safe(dir)) ||
        (dir_result != ESP_OK && dir_result != ESP_ERR_NOT_FOUND)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid dir parameter");
        return ESP_FAIL;
    }

    char path[sizeof(ROM_LOAD_DIR) + ROM_DIR_MAX + FF_LFN_BUF + 3];
    if (dir[0]) snprintf(path, sizeof(path), "%s/%s/%s", ROM_LOAD_DIR, dir, name);
    else        snprintf(path, sizeof(path), "%s/%s", ROM_LOAD_DIR, name);

    FILINFO info;
    sdc_lock();
    FRESULT fr = f_stat(path, &info);
    sdc_unlock();

    httpd_resp_set_type(req, "text/plain");
    if (fr == FR_OK && !(info.fattrib & AM_DIR)) {
        char resp[48];
        snprintf(resp, sizeof(resp), "yes %llu\r\n", (unsigned long long)info.fsize);
        httpd_resp_sendstr(req, resp);
    } else {
        httpd_resp_set_status(req, "404 Not Found");
        httpd_resp_sendstr(req, "no\r\n");
    }
    return ESP_OK;
}

/* Free bytes on the card, or UINT64_MAX if FatFs can't tell Call with sdc_lock() held. */
static uint64_t rom_load_free_bytes(void)
{
    DWORD nclst = 0;
    FATFS *fs   = NULL;
    if (f_getfree(CARD_MOUNTPOINT, &nclst, &fs) != FR_OK || !fs)
        return UINT64_MAX;
#if FF_MAX_SS != FF_MIN_SS
    uint64_t ssize = fs->ssize;
#else
    uint64_t ssize = FF_MAX_SS;
#endif
    return (uint64_t)nclst * fs->csize * ssize;
}

static esp_err_t handle_rom_load(httpd_req_t *req)
{
    char query[192]       = {0};
    char name[FF_LFN_BUF] = {0};
    char location[8]      = {0};
    char insert_str[8]    = {0};
    char dir[ROM_DIR_MAX + 1] = {0};
    char dir_path[sizeof(ROM_LOAD_DIR) + ROM_DIR_MAX + 2] = {0};
    const char *upload_dir = ROM_LOAD_DIR;
    bool do_insert        = true;
    bool create_roms_dir  = true;

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "name", name, sizeof(name)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "Missing required query parameter: ?name=game.a26");
        return ESP_FAIL;
    }
    url_decode_in_place(name);

    esp_err_t location_result = httpd_query_key_value(query, "location", location, sizeof(location));
    if (location_result == ESP_OK) {
        if (strcmp(location, "root") == 0) {
            upload_dir = CARD_MOUNTPOINT;
            create_roms_dir = false;
        } else if (strcmp(location, "roms") != 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                "Invalid location: use 'root' or 'roms'");
            return ESP_FAIL;
        }
    } else if (location_result != ESP_ERR_NOT_FOUND) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid location parameter");
        return ESP_FAIL;
    }

    /* ?dir=snes puts the file in /roms/snes/ (the folder a core's menu
     * lists), created if missing. Not allowed with location=root. */
    esp_err_t dir_result = httpd_query_key_value(query, "dir", dir, sizeof(dir));
    if (dir_result == ESP_OK) {
        if (!rom_dir_is_safe(dir) || !create_roms_dir) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                "Invalid dir: 1-16 lower-case letters, digits, '-' or '_', and not with location=root");
            return ESP_FAIL;
        }
        snprintf(dir_path, sizeof(dir_path), "%s/%s", ROM_LOAD_DIR, dir);
        upload_dir = dir_path;
    } else if (dir_result != ESP_ERR_NOT_FOUND) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid dir parameter");
        return ESP_FAIL;
    }

    if (httpd_query_key_value(query, "insert", insert_str, sizeof(insert_str)) == ESP_OK)
        do_insert = (strcmp(insert_str, "0") != 0);

    /* Auto-run after a successful C64 disk/PRG insert unless ?run=0 */
    char run_str[8] = {0};
    bool do_run     = true;
    if (httpd_query_key_value(query, "run", run_str, sizeof(run_str)) == ESP_OK)
        do_run = (strcmp(run_str, "0") != 0);

    if (!rom_load_name_is_safe(name)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "Invalid name: use a bare filename with an extension, no '/', '\\' or '..'");
        return ESP_FAIL;
    }

    if (req->content_len == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body");
        return ESP_FAIL;
    }

    /* No size cap: the body streams to the SD card in ROM_LOAD_RECV_BUF
     * chunks, so RAM never limits it. Only free space on the card does. */

    char path[sizeof(ROM_LOAD_DIR) + ROM_DIR_MAX + FF_LFN_BUF + 3];
    snprintf(path, sizeof(path), "%s/%s", upload_dir, name);

    ESP_LOGI(TAG, "ROM load: %u bytes -> %s", (unsigned)req->content_len, path);

    sdc_lock();
    if (create_roms_dir)
        f_mkdir(ROM_LOAD_DIR);  /* ignore error: FR_EXIST if it's already there */
    if (dir[0])
        f_mkdir(dir_path);      /* same */

    /* FA_CREATE_ALWAYS replaces a same-named file, so its space counts as free. */
    uint64_t free_bytes = rom_load_free_bytes();
    if (free_bytes != UINT64_MAX) {
        FILINFO fno;
        if (f_stat(path, &fno) == FR_OK && !(fno.fattrib & AM_DIR))
            free_bytes += fno.fsize;
        if ((uint64_t)req->content_len > free_bytes) {
            sdc_unlock();
            ESP_LOGE(TAG, "Not enough space for %s: need %u bytes, %u KB free", path,
                     (unsigned)req->content_len, (unsigned)(free_bytes / 1024));
            char msg[64];
            snprintf(msg, sizeof(msg), "Not enough space on the SD card (%u KB free)",
                     (unsigned)(free_bytes / 1024));
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
            return ESP_FAIL;
        }
    }

    FIL fil;
    if (f_open(&fil, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
        sdc_unlock();
        ESP_LOGE(TAG, "f_open failed for %s (no SD card?)", path);
        return send_service_unavailable(req, "SD card write failed (no card inserted?)\r\n");
    }

    char *buf = malloc(ROM_LOAD_RECV_BUF);
    if (!buf) {
        f_close(&fil);
        sdc_unlock();
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
        return ESP_FAIL;
    }

    size_t remaining = req->content_len;
    size_t written   = 0;
    bool recv_err  = false;

    while (remaining > 0) {
        int to_recv = (remaining < ROM_LOAD_RECV_BUF) ? (int)remaining : ROM_LOAD_RECV_BUF;
        int recv    = httpd_req_recv(req, buf, to_recv);
        if (recv == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (recv <= 0) {
            ESP_LOGE(TAG, "Receive error (%d) after %u bytes", recv, (unsigned)written);
            recv_err = true;
            break;
        }

        UINT bw = 0;
        if (f_write(&fil, buf, recv, &bw) != FR_OK || bw != (UINT)recv) {
            ESP_LOGE(TAG, "SD write error after %u bytes", (unsigned)written);
            recv_err = true;
            break;
        }

        written   += recv;
        remaining -= recv;
    }

    free(buf);
    f_close(&fil);

    if (recv_err) {
        f_unlink(path);  /* don't leave a half-written ROM the OSD could later pick up */
        sdc_unlock();
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Upload failed, partial file removed");
        return ESP_FAIL;
    }

    sdc_unlock();

    ESP_LOGI(TAG, "ROM write complete: %u bytes -> %s", (unsigned)written, path);

    rom_kind_t kind  = rom_load_kind(name);
    int        drive = rom_load_drive(kind);
    bool osd_open = osd_is_visible();
    bool inserted = false;
    unsigned long reads_before = sdc_get_read_count(drive);
    if (do_insert && !osd_open) {
        /* Select the uploaded file's directory before opening it, as the OSD
         * file browser does when a user picks a file. */
        sdc_set_default(drive, path);
        if (sdc_image_open(drive, name) == 0) {
            inserted = true;
        } else {
            ESP_LOGE(TAG, "sdc_image_open failed for %s", path);
        }
    } else if (do_insert && osd_open) {
        ESP_LOGW(TAG, "OSD is open -- file saved but skipping hot-insert to avoid a race");
    }

    /* Mounting a C64 disk only makes it visible to the core: BASIC still
     * needs LOAD"*",8,1 + RUN. A PRG in the PRG slot is injected into RAM by
     * the core (loader_sd_card.sv's inj_meminit), so it only needs RUN. A
     * cartridge starts by itself. Typing goes over the SPI keyboard path, so
     * no physical keyboard is needed. */
    bool autorun = false;
    if (inserted && do_run && (kind == ROM_KIND_C64_DISK || kind == ROM_KIND_C64_PRG))
        autorun = autorun_start(kind, drive, reads_before);

    const char *inserted_msg =
        kind == ROM_KIND_C64_DISK ? (autorun ? "Disk inserted; LOAD\"*\",8,1 typed, RUN follows when the drive goes quiet."
                                             : "Disk inserted.") :
        kind == ROM_KIND_C64_PRG  ? (autorun ? "Program loaded; RUN follows when the load finishes."
                                             : "Program loaded.") :
        kind == ROM_KIND_C64_CRT  ? "Cartridge inserted." :
                                    "Cartridge inserted.";

    const char *status_msg =
             !do_insert ? "Upload only (insert=0), not mounted." :
             inserted   ? inserted_msg :
             osd_open   ? "OSD is open; file saved but not mounted." :
                          "Mount failed (core not ready?); file saved.";
    char resp[sizeof(path) + 128];
    snprintf(resp, sizeof(resp),
             "ROM upload successful! %u bytes -> %s\r\n%s\r\n",
             (unsigned)written, path, status_msg);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, resp);

    return ESP_OK;
}

/* =========================================================================
 * POST /type
 *
 * Network keyboard. Types the request body over the same SPI keyboard path a
 * real USB/BLE keyboard uses, and drives the OSD with {token}s. Lets a person
 * or an AI agent operate the running core with no keyboard on the board.
 *
 *   Plain text            typed into the core (C64: uppercase, '"' = shift+2)
 *   {enter} {space}       Return / Space (select the entry when the OSD is open)
 *   {osd}                 toggle the OSD, like F12
 *   {show} {hide}         open / close the OSD
 *   {up} {down} {left} {right} {pgup} {pgdn} {select}   navigate the OSD
 *
 * Every request is logged as "NETKBD: <body>" so the WiFi log shows what was
 * sent right before the OSD's own "MNU:" lines.
 *
 *   curl -X POST http://<device-ip>:3232/type --data-binary "{show}{down}{select}"
 *   curl -X POST http://<device-ip>:3232/type --data-binary "LIST{enter}"
 *
 * Ported from the unmerged Aug 2026 branch feature/c64-autotype-load-run.
 * ========================================================================= */

#define TYPE_MAX_LEN 256

static esp_err_t handle_type_string(httpd_req_t *req)
{
    if (req->content_len <= 0 || req->content_len >= TYPE_MAX_LEN) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "Body must be 1..255 bytes of text to type");
        return ESP_FAIL;
    }

    char text[TYPE_MAX_LEN];
    int  received = 0;
    while (received < (int)req->content_len) {
        int recv = httpd_req_recv(req, text + received, req->content_len - received);
        if (recv == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (recv <= 0) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Receive error");
            return ESP_FAIL;
        }
        received += recv;
    }
    text[received] = '\0';

    ESP_LOGI(TAG, "NETKBD: %s", text);

    /* Split on {token} runs: plain text goes through hid_type_string(), each
     * {token} goes through hid_send_menu_command() to drive the OSD. */
    char  plain[TYPE_MAX_LEN];
    char  unknown[64] = {0};
    char *p = text;
    while (*p) {
        int plain_len = 0;
        while (*p && *p != '{' && plain_len < (int)sizeof(plain) - 1)
            plain[plain_len++] = *p++;
        if (plain_len > 0) {
            plain[plain_len] = '\0';
            hid_type_string(plain);
        }

        if (*p == '{') {
            char *end = strchr(p, '}');
            if (!end) break;  /* unterminated token, stop */
            char   token[16];
            size_t tok_len = (size_t)(end - p - 1);
            if (tok_len >= sizeof(token)) tok_len = sizeof(token) - 1;
            memcpy(token, p + 1, tok_len);
            token[tok_len] = '\0';
            if (!strcasecmp(token, "enter") || !strcasecmp(token, "return"))
                hid_type_string("\r");
            else if (!strcasecmp(token, "space"))
                hid_type_string(" ");
            else if (!hid_send_menu_command(token)) {
                ESP_LOGW(TAG, "NETKBD: unrecognized token {%s}", token);
                if (!unknown[0]) snprintf(unknown, sizeof(unknown), "{%s}", token);
            }
            p = end + 1;
        }
    }

    char resp[128];
    if (unknown[0])
        snprintf(resp, sizeof(resp), "Typed, but ignored unknown token %s.\r\n", unknown);
    else
        snprintf(resp, sizeof(resp), "Typed.\r\n");
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, resp);
    return ESP_OK;
}

/* =========================================================================
 * Public API
 * ========================================================================= */

void net_recovery_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port       = CONFIG_NET_RECOVERY_PORT;
    /* status, goto-loader, rom-load, type, rom-exists, plus one OPTIONS preflight for each POST endpoint. */
    cfg.max_uri_handlers  = 8;
    cfg.stack_size        = 8192;
    cfg.recv_wait_timeout = 15;  /* 15 s per recv -- long stalls indicate a dead TCP connection */
    cfg.send_wait_timeout = 15;

    httpd_handle_t server = NULL;
    if (httpd_start(&server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start HTTP server on port %d", CONFIG_NET_RECOVERY_PORT);
        return;
    }

    static const httpd_uri_t status_uri = {
        .uri     = "/",
        .method  = HTTP_GET,
        .handler = handle_status,
    };
    httpd_register_uri_handler(server, &status_uri);

    static const httpd_uri_t goto_loader_uri = {
        .uri     = "/goto-loader",
        .method  = HTTP_POST,
        .handler = handle_goto_loader,
    };
    httpd_register_uri_handler(server, &goto_loader_uri);

    static const httpd_uri_t rom_load_uri = {
        .uri     = "/rom-load",
        .method  = HTTP_POST,
        .handler = handle_rom_load,
    };
    httpd_register_uri_handler(server, &rom_load_uri);

    static const httpd_uri_t rom_exists_uri = {
        .uri     = "/rom-exists",
        .method  = HTTP_GET,
        .handler = handle_rom_exists,
    };
    httpd_register_uri_handler(server, &rom_exists_uri);

    static const httpd_uri_t type_uri = {
        .uri     = "/type",
        .method  = HTTP_POST,
        .handler = handle_type_string,
    };
    httpd_register_uri_handler(server, &type_uri);

    /* OPTIONS preflight for every POST endpoint (Chrome sends this before
     * each cross-origin POST when Private Network Access is in play). */
    static const char *cors_paths[] = { "/goto-loader", "/rom-load", "/type" };
    static httpd_uri_t options_uris[3];
    for (size_t i = 0; i < sizeof(cors_paths) / sizeof(cors_paths[0]); i++) {
        options_uris[i].uri     = cors_paths[i];
        options_uris[i].method  = HTTP_OPTIONS;
        options_uris[i].handler = handle_options_preflight;
        httpd_register_uri_handler(server, &options_uris[i]);
    }

    ESP_LOGI(TAG, "Network recovery server ready on port %d", CONFIG_NET_RECOVERY_PORT);
    ESP_LOGI(TAG, "  CORS origin  : %s", CONFIG_NET_RECOVERY_CORS_ALLOW_ORIGIN);
    ESP_LOGI(TAG, "  Status       : curl http://<device-ip>:%d/", CONFIG_NET_RECOVERY_PORT);
    ESP_LOGI(TAG, "  Goto loader  : curl -X POST http://<device-ip>:%d/goto-loader", CONFIG_NET_RECOVERY_PORT);
    ESP_LOGI(TAG, "  ROM load (SD): curl -X POST \"http://<device-ip>:%d/rom-load?name=game.a26\" --data-binary @game.a26",
             CONFIG_NET_RECOVERY_PORT);
    ESP_LOGI(TAG, "  Keyboard     : curl -X POST http://<device-ip>:%d/type --data-binary \"{show}\"",
             CONFIG_NET_RECOVERY_PORT);
}

#endif /* CONFIG_WIFI_LOG_ENABLE && CONFIG_NET_RECOVERY_ENABLE */
