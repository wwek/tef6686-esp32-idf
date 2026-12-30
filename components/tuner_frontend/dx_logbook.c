#include "dx_logbook.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static StaticSemaphore_t s_lb_mutex_buf;
static SemaphoreHandle_t s_lb_mutex;
static inline void lb_lock(void)
{
    if (s_lb_mutex == NULL) {
        s_lb_mutex = xSemaphoreCreateMutexStatic(&s_lb_mutex_buf);
    }
    if (s_lb_mutex != NULL) {
        xSemaphoreTake(s_lb_mutex, portMAX_DELAY);
    }
}
static inline void lb_unlock(void)
{
    if (s_lb_mutex != NULL) {
        xSemaphoreGive(s_lb_mutex);
    }
}
#else
static inline void lb_lock(void) {}
static inline void lb_unlock(void) {}
#endif

static const char *const k_csv_header = "utc,band,freq_khz,level_dbf,pi,ps,long_ps,rt_eibi\n";
static dx_logbook_t s_global_lb;

static bool field_needs_formula_guard(const char *src)
{
    if (src == NULL || src[0] == '\0') {
        return false;
    }
    const char *p = src;
    while (*p == ' ') {
        p++;
    }
    char c = *p;
    if (c == '=' || c == '+' || c == '-' || c == '@') {
        return true;
    }
    // Also neutralize leading tab / CR / LF anywhere before the first visible char.
    return (src[0] == '\t' || src[0] == '\r' || src[0] == '\n');
}

const char *dx_logbook_csv_header(void)
{
    return k_csv_header;
}

static size_t append_csv_field(char *dst, size_t cap, size_t pos, const char *src,
                               bool add_comma, bool neutralize_formula)
{
    if (pos + 1U >= cap) {
        return pos;
    }
    if (add_comma) {
        dst[pos++] = ',';
    }
    if (src == NULL) {
        return pos;
    }
    bool add_guard = neutralize_formula && field_needs_formula_guard(src);
    bool need_quote = false;
    for (const char *p = src; *p != '\0'; p++) {
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r' || *p == '\t') {
            need_quote = true;
            break;
        }
    }
    if (need_quote && pos + 1U < cap) {
        dst[pos++] = '"';
    }
    if (add_guard && pos + 1U < cap) {
        dst[pos++] = '\'';
    }
    for (const char *p = src; *p != '\0' && pos + 2U < cap; p++) {
        char c = *p;
        if (c == '\r' || c == '\n') {
            c = ' ';
        }
        if (c == '"') {
            if (pos + 3U >= cap) break;
            dst[pos++] = '"';
            dst[pos++] = '"';
        } else {
            dst[pos++] = c;
        }
    }
    if (need_quote && pos + 1U < cap) {
        dst[pos++] = '"';
    }
    return pos;
}

size_t dx_logbook_format_csv_line(const dx_log_entry_t *entry, char *buf, size_t len)
{
    if (entry == NULL || buf == NULL || len < 16U) {
        return 0U;
    }
    char freq_s[16];
    char lvl_s[16];
    snprintf(freq_s, sizeof(freq_s), "%u", (unsigned)entry->freq_khz);
    int whole = entry->level_db10 / 10;
    int frac = abs(entry->level_db10 % 10);
    snprintf(lvl_s, sizeof(lvl_s), "%d.%d", whole, frac);

    size_t pos = 0U;
    pos = append_csv_field(buf, len - 2U, pos, entry->utc[0] ? entry->utc : "--", false, false);
    pos = append_csv_field(buf, len - 2U, pos, entry->band[0] ? entry->band : "FM", true, false);
    pos = append_csv_field(buf, len - 2U, pos, freq_s, true, false);
    pos = append_csv_field(buf, len - 2U, pos, lvl_s, true, false);
    pos = append_csv_field(buf, len - 2U, pos, entry->pi, true, false);
    pos = append_csv_field(buf, len - 2U, pos, entry->ps, true, true);
    pos = append_csv_field(buf, len - 2U, pos, entry->long_ps, true, true);
    pos = append_csv_field(buf, len - 2U, pos, entry->info, true, true);
    buf[pos++] = '\n';
    buf[pos] = '\0';
    return pos;
}

static size_t append_json_escaped(char *dst, size_t cap, size_t pos, const char *src)
{
    if (src == NULL) {
        return pos;
    }
    for (const char *p = src; *p != '\0' && pos + 2U < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') {
            if (pos + 3U >= cap) break;
            dst[pos++] = '\\';
            dst[pos++] = (char)c;
        } else if (c < 0x20U) {
            dst[pos++] = ' ';
        } else {
            dst[pos++] = (char)c;
        }
    }
    return pos;
}

size_t dx_logbook_format_udp_json(const dx_log_entry_t *entry, char *buf, size_t len)
{
    if (entry == NULL || buf == NULL || len < 64U) {
        return 0U;
    }
    int whole = entry->level_db10 / 10;
    int frac = abs(entry->level_db10 % 10);
    int n = snprintf(buf, len,
                     "{\"type\":\"dx_log\",\"utc\":\"%s\",\"band\":\"%s\","
                     "\"freq_khz\":%u,\"level_dbf\":%d.%d,\"pi\":\"%s\",\"ps\":\"",
                     entry->utc[0] ? entry->utc : "--",
                     entry->band[0] ? entry->band : "FM",
                     (unsigned)entry->freq_khz, whole, frac, entry->pi);
    if (n < 0 || (size_t)n >= len - 8U) {
        return 0U;
    }
    size_t pos = (size_t)n;
    pos = append_json_escaped(buf, len - 24U, pos, entry->ps);
    int n2 = snprintf(buf + pos, len - pos, "\",\"info\":\"");
    if (n2 > 0 && pos + (size_t)n2 < len - 4U) {
        pos += (size_t)n2;
        pos = append_json_escaped(buf, len - 4U, pos, entry->info);
    }
    if (pos + 3U < len) {
        buf[pos++] = '"';
        buf[pos++] = '}';
        buf[pos++] = '\n';
        buf[pos] = '\0';
    }
    return pos;
}

static bool dedup_contains(const dx_logbook_t *lb, const dx_log_entry_t *e)
{
    for (uint32_t i = 0U; i < lb->dedup_count; i++) {
        if (lb->dedup[i].freq_khz == e->freq_khz &&
            strcmp(lb->dedup[i].band, e->band) == 0 &&
            strcmp(lb->dedup[i].pi, e->pi) == 0) {
            return true;
        }
    }
    return false;
}

static void dedup_record(dx_logbook_t *lb, const dx_log_entry_t *e)
{
    uint32_t slot = lb->dedup_head % DX_LOGBOOK_DEDUP_SLOTS;
    strncpy(lb->dedup[slot].band, e->band, sizeof(lb->dedup[slot].band) - 1U);
    lb->dedup[slot].band[sizeof(lb->dedup[slot].band) - 1U] = '\0';
    lb->dedup[slot].freq_khz = e->freq_khz;
    strncpy(lb->dedup[slot].pi, e->pi, sizeof(lb->dedup[slot].pi) - 1U);
    lb->dedup[slot].pi[sizeof(lb->dedup[slot].pi) - 1U] = '\0';
    lb->dedup_head = (lb->dedup_head + 1U) % DX_LOGBOOK_DEDUP_SLOTS;
    if (lb->dedup_count < DX_LOGBOOK_DEDUP_SLOTS) {
        lb->dedup_count++;
    }
}

static bool parse_csv_field(const char **p, char *out, size_t out_sz)
{
    if (out_sz == 0U) {
        return false;
    }
    out[0] = '\0';
    const char *s = *p;
    if (*s == '\0' || *s == '\n' || *s == '\r') {
        return false;
    }
    size_t n = 0U;
    if (*s == '"') {
        s++;
        while (*s != '\0' && *s != '\n' && *s != '\r') {
            if (*s == '"') {
                if (s[1] == '"') {
                    if (n + 1U < out_sz) out[n++] = '"';
                    s += 2;
                    continue;
                }
                s++;
                break;
            }
            if (n + 1U < out_sz) out[n++] = *s;
            s++;
        }
        if (*s == ',') s++;
    } else {
        while (*s != '\0' && *s != ',' && *s != '\n' && *s != '\r') {
            if (n + 1U < out_sz) out[n++] = *s;
            s++;
        }
        if (*s == ',') s++;
    }
    out[n] = '\0';
    *p = s;
    return true;
}

static bool parse_csv_line(const char *line, dx_log_entry_t *e)
{
    memset(e, 0, sizeof(*e));
    const char *p = line;
    char freq_s[16] = {0};
    char lvl_s[16] = {0};
    if (!parse_csv_field(&p, e->utc, sizeof(e->utc))) return false;
    if (strcmp(e->utc, "utc") == 0) return false; // Header row
    (void)parse_csv_field(&p, e->band, sizeof(e->band));
    (void)parse_csv_field(&p, freq_s, sizeof(freq_s));
    (void)parse_csv_field(&p, lvl_s, sizeof(lvl_s));
    (void)parse_csv_field(&p, e->pi, sizeof(e->pi));
    (void)parse_csv_field(&p, e->ps, sizeof(e->ps));
    (void)parse_csv_field(&p, e->long_ps, sizeof(e->long_ps));
    (void)parse_csv_field(&p, e->info, sizeof(e->info));

    e->freq_khz = (uint32_t)strtoul(freq_s, NULL, 10);
    if (e->freq_khz == 0U) {
        return false;
    }
    double lv = strtod(lvl_s, NULL);
    e->level_db10 = (int16_t)(lv * 10.0 + (lv >= 0.0 ? 0.5 : -0.5));
    return true;
}

bool dx_logbook_open(dx_logbook_t *lb, const char *csv_path)
{
    if (lb == NULL || csv_path == NULL || csv_path[0] == '\0') {
        return false;
    }
    memset(lb, 0, sizeof(*lb));
    strncpy(lb->path, csv_path, sizeof(lb->path) - 1U);
    lb->path[sizeof(lb->path) - 1U] = '\0';
    lb->ready = true;

    struct stat st;
    if (stat(lb->path, &st) == 0 && st.st_size > 0) {
        lb->bytes = (uint32_t)st.st_size;
        FILE *fp = fopen(lb->path, "r");
        if (fp != NULL) {
            char line[256];
            while (fgets(line, sizeof(line), fp) != NULL) {
                dx_log_entry_t tmp;
                if (parse_csv_line(line, &tmp)) {
                    lb->entries++;
                    dedup_record(lb, &tmp);
                }
            }
            fclose(fp);
        }
    }
    return true;
}

dx_log_result_t dx_logbook_append(dx_logbook_t *lb, const dx_log_entry_t *entry)
{
    if (lb == NULL || !lb->ready || entry == NULL || entry->freq_khz == 0U) {
        return DX_LOG_ERR_NOT_READY;
    }
    // Shield 2: RAM deduplication (same band + freq_khz + PI)
    if (dedup_contains(lb, entry)) {
        lb->dedup_skipped++;
        return DX_LOG_DUPLICATE;
    }

    char line[256];
    size_t line_len = dx_logbook_format_csv_line(entry, line, sizeof(line));
    if (line_len == 0U) {
        return DX_LOG_ERR_IO;
    }

    size_t header_len = (lb->bytes == 0U) ? strlen(k_csv_header) : 0U;
    // Shield 4: 128 KB / 1000 entries hard quota cap
    if (lb->entries >= DX_LOGBOOK_MAX_ENTRIES ||
        (uint64_t)lb->bytes + (uint64_t)header_len + (uint64_t)line_len > (uint64_t)DX_LOGBOOK_MAX_BYTES) {
        return DX_LOG_ERR_QUOTA;
    }

    // Shield 3: Single sequential O_APPEND write
    int fd = open(lb->path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) {
        return DX_LOG_ERR_IO;
    }
    bool ok = true;
    if (header_len > 0U) {
        if (write(fd, k_csv_header, header_len) != (ssize_t)header_len) {
            ok = false;
        }
    }
    if (ok && write(fd, line, line_len) != (ssize_t)line_len) {
        ok = false;
    }
    close(fd);
    if (!ok) {
        return DX_LOG_ERR_IO;
    }

    lb->bytes += (uint32_t)(header_len + line_len);
    lb->entries++;
    dedup_record(lb, entry);
    return DX_LOG_OK;
}

void dx_logbook_stats(const dx_logbook_t *lb, dx_log_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->max_entries = DX_LOGBOOK_MAX_ENTRIES;
    out->max_bytes = DX_LOGBOOK_MAX_BYTES;
    if (lb == NULL || !lb->ready) {
        return;
    }
    out->ready = true;
    out->entries = lb->entries;
    out->bytes = lb->bytes;
    out->dedup_skipped = lb->dedup_skipped;
}

bool dx_logbook_clear(dx_logbook_t *lb)
{
    if (lb == NULL || !lb->ready) {
        return false;
    }
    (void)unlink(lb->path);
    lb->entries = 0U;
    lb->bytes = 0U;
    lb->dedup_count = 0U;
    lb->dedup_head = 0U;
    return true;
}

size_t dx_logbook_read_recent(const dx_logbook_t *lb, dx_log_entry_t *out, size_t max_out)
{
    if (lb == NULL || !lb->ready || out == NULL || max_out == 0U) {
        return 0U;
    }
    FILE *fp = fopen(lb->path, "r");
    if (fp == NULL) {
        return 0U;
    }
    // Small ring buffer to capture the last max_out entries without loading full CSV into RAM
    dx_log_entry_t *ring = (dx_log_entry_t *)calloc(max_out, sizeof(dx_log_entry_t));
    if (ring == NULL) {
        fclose(fp);
        return 0U;
    }
    size_t total = 0U;
    char line[256];
    while (fgets(line, sizeof(line), fp) != NULL) {
        dx_log_entry_t e;
        if (parse_csv_line(line, &e)) {
            ring[total % max_out] = e;
            total++;
        }
    }
    fclose(fp);

    size_t count = total < max_out ? total : max_out;
    for (size_t i = 0U; i < count; i++) {
        // Return newest first
        size_t idx = (total - 1U - i) % max_out;
        out[i] = ring[idx];
    }
    free(ring);
    return count;
}

bool dx_logbook_global_init(const char *csv_path)
{
    lb_lock();
    bool ok = dx_logbook_open(&s_global_lb, csv_path);
    lb_unlock();
    return ok;
}

dx_log_result_t dx_logbook_global_add(const dx_log_entry_t *entry)
{
    lb_lock();
    dx_log_result_t res = dx_logbook_append(&s_global_lb, entry);
    lb_unlock();
    return res;
}

void dx_logbook_global_get_stats(dx_log_stats_t *out)
{
    lb_lock();
    dx_logbook_stats(&s_global_lb, out);
    lb_unlock();
}

size_t dx_logbook_global_read_recent(dx_log_entry_t *out, size_t max_out)
{
    lb_lock();
    size_t n = dx_logbook_read_recent(&s_global_lb, out, max_out);
    lb_unlock();
    return n;
}

bool dx_logbook_export_csv(const dx_logbook_t *lb, dx_log_export_cb_t cb, void *ctx)
{
    if (cb == NULL) {
        return false;
    }
    if (lb == NULL || !lb->ready) {
        return cb(k_csv_header, strlen(k_csv_header), ctx);
    }
    FILE *fp = fopen(lb->path, "rb");
    if (fp == NULL) {
        return cb(k_csv_header, strlen(k_csv_header), ctx);
    }
    char chunk[512];
    bool ok = true;
    while (true) {
        size_t n = fread(chunk, 1U, sizeof(chunk), fp);
        if (n == 0U) {
            break;
        }
        if (!cb(chunk, n, ctx)) {
            ok = false;
            break;
        }
    }
    fclose(fp);
    return ok;
}

bool dx_logbook_global_export_csv(dx_log_export_cb_t cb, void *ctx)
{
    lb_lock();
    bool ok = dx_logbook_export_csv(&s_global_lb, cb, ctx);
    lb_unlock();
    return ok;
}

bool dx_logbook_global_clear(void)
{
    lb_lock();
    bool ok = dx_logbook_clear(&s_global_lb);
    lb_unlock();
    return ok;
}

const char *dx_logbook_global_path(void)
{
    return s_global_lb.ready ? s_global_lb.path : "";
}
