#include "eibi_db.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *eibi_alloc(size_t sz)
{
    void *p = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL) {
        p = malloc(sz);
    }
    return p;
}
#else
static void *eibi_alloc(size_t sz)
{
    return malloc(sz);
}
#endif

typedef struct __attribute__((packed)) {
    uint16_t freq;   // kHz
    uint16_t name;   // station table index
    uint32_t packed; // start(11) | end(11)<<11 | days(7)<<22 | lang_hi(3)<<29
    uint8_t itu;
    uint8_t lang;    // low 8 bits
    uint8_t tgt;
} eibi_record_t;

typedef struct __attribute__((packed)) {
    char magic[4];      // "EIBI"
    uint8_t version;    // 1
    uint8_t reserved;
    uint16_t counts[4]; // stations, itu, lang, target
    uint32_t records;
    uint32_t tables[4]; // file offset of each string table
    char season[8];
    char updated[16];
} eibi_trailer_t;

enum {
    EIBI_TBL_NAME = 0,
    EIBI_TBL_ITU  = 1,
    EIBI_TBL_LANG = 2,
    EIBI_TBL_TGT  = 3,
    EIBI_TBL_COUNT = 4,
};

typedef struct {
    char *buf;
    uint16_t *offs;
    uint16_t used;
    uint16_t cap;
    uint16_t count;
    uint16_t maxcount;
} eibi_strtab_t;

struct eibi_builder {
    FILE *fp;
    eibi_strtab_t tables[EIBI_TBL_COUNT];
    eibi_record_t window[4];
    uint8_t held;
    uint8_t write_buf[sizeof(eibi_record_t) * 64U];
    size_t buffered;
    uint32_t written;
    bool ok;
    bool limit_hit;
    char season[EIBI_SEASON_MAX + 1U];
    char updated[EIBI_UPDATED_MAX + 1U];
};

static inline uint16_t rec_start(const eibi_record_t *r) { return (uint16_t)(r->packed & 0x7FFU); }
static inline uint16_t rec_end(const eibi_record_t *r)   { return (uint16_t)((r->packed >> 11) & 0x7FFU); }
static inline uint8_t  rec_days(const eibi_record_t *r)  { return (uint8_t)((r->packed >> 22) & 0x7FU); }
static inline uint16_t rec_lang(const eibi_record_t *r)  { return (uint16_t)(r->lang | (((r->packed >> 29) & 0x07U) << 8)); }

static bool strtab_init(eibi_strtab_t *t, uint16_t bytes, uint16_t max_entries)
{
    memset(t, 0, sizeof(*t));
    t->buf = (char *)eibi_alloc(bytes);
    t->offs = (uint16_t *)eibi_alloc((size_t)max_entries * sizeof(uint16_t));
    if (t->buf == NULL || t->offs == NULL) {
        free(t->buf);
        free(t->offs);
        memset(t, 0, sizeof(*t));
        return false;
    }
    t->cap = bytes;
    t->maxcount = max_entries;
    return true;
}

static void strtab_free(eibi_strtab_t *t)
{
    free(t->buf);
    free(t->offs);
    memset(t, 0, sizeof(*t));
}

static int strtab_add(eibi_strtab_t *t, const char *s)
{
    for (uint16_t i = 0U; i < t->count; i++) {
        if (strcmp(t->buf + t->offs[i], s) == 0) {
            return (int)i;
        }
    }
    size_t len = strlen(s) + 1U;
    if (t->count >= t->maxcount || (size_t)t->used + len > (size_t)t->cap) {
        return -1;
    }
    memcpy(t->buf + t->used, s, len);
    t->offs[t->count] = t->used;
    t->used = (uint16_t)(t->used + len);
    return (int)(t->count++);
}

static bool strtab_write(const eibi_strtab_t *t, FILE *fp)
{
    uint16_t base = (uint16_t)(t->count * 2U);
    for (uint16_t i = 0U; i < t->count; i++) {
        uint16_t o = (uint16_t)(t->offs[i] + base);
        if (fwrite(&o, 1U, 2U, fp) != 2U) {
            return false;
        }
    }
    if (t->used > 0U && fwrite(t->buf, 1U, t->used, fp) != t->used) {
        return false;
    }
    return true;
}

static void copy_field(const char *line, size_t len, size_t from, size_t to,
                       char *out, size_t size)
{
    if (size == 0U) {
        return;
    }
    out[0] = '\0';
    if (from >= len) {
        return;
    }
    if (to > len) {
        to = len;
    }
    while (to > from && (line[to - 1U] == ' ' || line[to - 1U] == '\r' || line[to - 1U] == '\n')) {
        to--;
    }
    while (from < to && line[from] == ' ') {
        from++;
    }
    size_t n = to - from;
    if (n >= size) {
        n = size - 1U;
    }
    memcpy(out, line + from, n);
    out[n] = '\0';
}

void eibi_fold_latin1(char *s)
{
    static const char k_fold[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    if (s == NULL) {
        return;
    }
    for (; *s != '\0'; s++) {
        uint8_t c = (uint8_t)*s;
        if (c >= 0xC0U) {
            *s = k_fold[c - 0xC0U];
        } else if (c >= 0x80U) {
            *s = '?';
        }
    }
}

static int parse_minutes(const char *p)
{
    for (int i = 0; i < 4; i++) {
        if (!isdigit((unsigned char)p[i])) {
            return -1;
        }
    }
    int h = (p[0] - '0') * 10 + (p[1] - '0');
    int m = (p[2] - '0') * 10 + (p[3] - '0');
    if (h > 24 || m > 59 || (h == 24 && m > 0)) {
        return -1;
    }
    return h * 60 + m;
}

uint8_t eibi_parse_days(const char *s)
{
    static const char *const k_names[7] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };
    static const char *const k_months[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    if (s == NULL || *s == '\0') {
        return 0x7FU;
    }
    for (int i = 0; i < 12; i++) {
        if (strstr(s, k_months[i]) != NULL) {
            return 0x7FU;
        }
    }
    uint8_t mask = 0U;
    int last = -1;
    bool range = false;
    while (*s != '\0') {
        int day = -1;
        if (s[0] >= '1' && s[0] <= '7' && s[1] != '.') {
            day = s[0] - '1';
            s++;
        } else if (s[0] >= '0' && s[0] <= '9') {
            s++;
            continue;
        } else {
            for (int i = 0; i < 7; i++) {
                if (strncmp(s, k_names[i], 2) == 0) {
                    day = i;
                    break;
                }
            }
            if (day >= 0) {
                s += 2;
            } else {
                if (*s == '-' && last >= 0) {
                    range = true;
                }
                s++;
                continue;
            }
        }
        if (range && last >= 0) {
            for (int d = last; ; d = (d + 1) % 7) {
                mask |= (uint8_t)(1U << d);
                if (d == day) {
                    break;
                }
            }
            range = false;
        } else {
            mask |= (uint8_t)(1U << day);
        }
        last = day;
    }
    return mask != 0U ? mask : 0x7FU;
}

static void builder_flush_buf(eibi_builder_t *b)
{
    if (b->buffered > 0U) {
        if (fwrite(b->write_buf, 1U, b->buffered, b->fp) != b->buffered) {
            b->ok = false;
        }
        b->buffered = 0U;
    }
}

static void builder_emit(eibi_builder_t *b, const eibi_record_t *r)
{
    if (b->written >= EIBI_MAX_RECORDS ||
        ((uint64_t)(b->written + 1U) * (uint64_t)sizeof(*r) + 64U) > (uint64_t)EIBI_MAX_FILE_BYTES) {
        b->limit_hit = true;
        b->ok = false;
        return;
    }
    memcpy(b->write_buf + b->buffered, r, sizeof(*r));
    b->buffered += sizeof(*r);
    b->written++;
    if (b->buffered >= sizeof(b->write_buf)) {
        builder_flush_buf(b);
    }
}

static void builder_push_sorted(eibi_builder_t *b, const eibi_record_t *r)
{
    uint8_t pos = b->held;
    while (pos > 0U && b->window[pos - 1U].freq > r->freq) {
        b->window[pos] = b->window[pos - 1U];
        pos--;
    }
    b->window[pos] = *r;
    b->held++;
    if (b->held == 4U) {
        builder_emit(b, &b->window[0]);
        for (uint8_t i = 1U; i < 4U; i++) {
            b->window[i - 1U] = b->window[i];
        }
        b->held = 3U;
    }
}

static void try_parse_header_meta(eibi_builder_t *b, const char *line, size_t len)
{
    // Header line in eibi.txt typically contains e.g. "B26" / "A26" and "Updated: Dec 05, 2026"
    if (b->season[0] == '\0' && len >= 3U) {
        for (size_t i = 0U; i + 3U <= len; i++) {
            if ((line[i] == 'A' || line[i] == 'B') &&
                isdigit((unsigned char)line[i + 1U]) &&
                isdigit((unsigned char)line[i + 2U]) &&
                (i == 0U || !isalnum((unsigned char)line[i - 1U])) &&
                (i + 3U == len || !isalnum((unsigned char)line[i + 3U]))) {
                b->season[0] = line[i];
                b->season[1] = line[i + 1U];
                b->season[2] = line[i + 2U];
                b->season[3] = '\0';
                break;
            }
        }
    }
    if (b->updated[0] == '\0') {
        const char *u = strstr(line, "Updated:");
        if (u != NULL) {
            u += 8;
            while (*u == ' ') u++;
            size_t n = 0U;
            while (u[n] != '\0' && u[n] != '\r' && u[n] != '\n' && n < EIBI_UPDATED_MAX) {
                b->updated[n] = u[n];
                n++;
            }
            while (n > 0U && b->updated[n - 1U] == ' ') n--;
            b->updated[n] = '\0';
        }
    }
}

eibi_builder_t *eibi_builder_create(FILE *out_fp)
{
    if (out_fp == NULL) {
        return NULL;
    }
    eibi_builder_t *b = (eibi_builder_t *)eibi_alloc(sizeof(eibi_builder_t));
    if (b == NULL) {
        return NULL;
    }
    memset(b, 0, sizeof(*b));
    b->fp = out_fp;
    b->ok = true;

    // Budgets sized for full global eibi.txt while fitting classic ESP32 DRAM (~28 KB total)
    bool ok = strtab_init(&b->tables[EIBI_TBL_NAME], 18432U, 1600U) &&
              strtab_init(&b->tables[EIBI_TBL_ITU],  1024U,  255U) &&
              strtab_init(&b->tables[EIBI_TBL_LANG], 2048U,  512U) &&
              strtab_init(&b->tables[EIBI_TBL_TGT],  1024U,  255U);
    if (!ok) {
        eibi_builder_destroy(b);
        return NULL;
    }
    return b;
}

bool eibi_builder_feed_line(eibi_builder_t *b, const char *line, size_t len)
{
    if (b == NULL || line == NULL || !b->ok) {
        return false;
    }
    if (len < 36U || !isdigit((unsigned char)line[0])) {
        try_parse_header_meta(b, line, len);
        return true;
    }

    char *endp = NULL;
    double khz = strtod(line, &endp);
    if (endp == line || khz < 1.0 || khz > 65535.0) {
        return true;
    }
    if (line[18] != '-') {
        return true;
    }
    int start = parse_minutes(line + 14);
    int end = parse_minutes(line + 19);
    if (start < 0 || end < 0) {
        return true;
    }

    char days[8], itu[EIBI_ITU_MAX], name[EIBI_NAME_MAX], lang[EIBI_LANG_MAX], tgt[EIBI_TGT_MAX];
    copy_field(line, len, 24, 30, days, sizeof(days));
    copy_field(line, len, 30, 34, itu, sizeof(itu));
    copy_field(line, len, 34, 57, name, sizeof(name));
    copy_field(line, len, 57, 63, lang, sizeof(lang));
    copy_field(line, len, 63, 72, tgt, sizeof(tgt));
    eibi_fold_latin1(name);
    if (name[0] == '\0') {
        return true;
    }

    int ni = strtab_add(&b->tables[EIBI_TBL_NAME], name);
    int ii = strtab_add(&b->tables[EIBI_TBL_ITU], itu);
    int li = strtab_add(&b->tables[EIBI_TBL_LANG], lang);
    int ti = strtab_add(&b->tables[EIBI_TBL_TGT], tgt);
    if (ni < 0 || ii < 0 || li < 0 || ti < 0) {
        return true; // Skip overflow entry cleanly without failing whole schedule
    }

    eibi_record_t r;
    r.freq = (uint16_t)(khz + 0.5);
    r.name = (uint16_t)ni;
    r.packed = ((uint32_t)start & 0x7FFU) |
               (((uint32_t)end & 0x7FFU) << 11) |
               (((uint32_t)eibi_parse_days(days) & 0x7FU) << 22) |
               (((uint32_t)((unsigned)li >> 8) & 0x07U) << 29);
    r.itu = (uint8_t)ii;
    r.lang = (uint8_t)(li & 0xFF);
    r.tgt = (uint8_t)ti;

    if ((uint32_t)(b->written + b->held) >= EIBI_MAX_RECORDS) {
        b->limit_hit = true;
        b->ok = false;
        return false;
    }

    builder_push_sorted(b, &r);
    return b->ok;
}

bool eibi_builder_quota_exceeded(const eibi_builder_t *b)
{
    return (b != NULL) && b->limit_hit;
}

bool eibi_builder_finish(eibi_builder_t *b, uint32_t *out_records)
{
    if (b == NULL || !b->ok || b->fp == NULL) {
        return false;
    }
    for (uint8_t i = 0U; i < b->held; i++) {
        builder_emit(b, &b->window[i]);
    }
    b->held = 0U;
    builder_flush_buf(b);
    if (!b->ok || b->written == 0U) {
        return false;
    }

    eibi_trailer_t tr;
    memset(&tr, 0, sizeof(tr));
    memcpy(tr.magic, "EIBI", 4U);
    tr.version = 1U;
    tr.records = b->written;
    for (int t = 0; t < EIBI_TBL_COUNT; t++) {
        long pos = ftell(b->fp);
        if (pos < 0) {
            return false;
        }
        tr.tables[t] = (uint32_t)pos;
        tr.counts[t] = b->tables[t].count;
        if (!strtab_write(&b->tables[t], b->fp)) {
            return false;
        }
    }
    strncpy(tr.season, b->season[0] ? b->season : "CUSTOM", sizeof(tr.season));
    strncpy(tr.updated, b->updated, sizeof(tr.updated));

    if (fwrite(&tr, 1U, sizeof(tr), b->fp) != sizeof(tr)) {
        return false;
    }
    long final_sz = ftell(b->fp);
    if (final_sz < 0 || (uint64_t)final_sz > (uint64_t)EIBI_MAX_FILE_BYTES) {
        b->limit_hit = true;
        b->ok = false;
        return false;
    }
    if (fflush(b->fp) != 0) {
        return false;
    }
    if (out_records != NULL) {
        *out_records = b->written;
    }
    return true;
}

void eibi_builder_destroy(eibi_builder_t *b)
{
    if (b == NULL) {
        return;
    }
    for (int t = 0; t < EIBI_TBL_COUNT; t++) {
        strtab_free(&b->tables[t]);
    }
    free(b);
}

static bool read_trailer(FILE *fp, eibi_trailer_t *tr, size_t *out_fsize)
{
    if (fseek(fp, 0L, SEEK_END) != 0) {
        return false;
    }
    long fsz = ftell(fp);
    if (fsz < (long)(sizeof(eibi_trailer_t) + sizeof(eibi_record_t))) {
        return false;
    }
    if (fseek(fp, fsz - (long)sizeof(eibi_trailer_t), SEEK_SET) != 0) {
        return false;
    }
    if (fread(tr, 1U, sizeof(*tr), fp) != sizeof(*tr)) {
        return false;
    }
    if (memcmp(tr->magic, "EIBI", 4U) != 0 || tr->version != 1U) {
        return false;
    }
    if ((uint64_t)tr->records * (uint64_t)sizeof(eibi_record_t) > (uint64_t)fsz) {
        return false;
    }
    if (out_fsize != NULL) {
        *out_fsize = (size_t)fsz;
    }
    return true;
}

static bool read_record(FILE *fp, uint32_t idx, eibi_record_t *r)
{
    if (fseek(fp, (long)(idx * sizeof(eibi_record_t)), SEEK_SET) != 0) {
        return false;
    }
    return fread(r, 1U, sizeof(*r), fp) == sizeof(*r);
}

static bool read_table_string(FILE *fp, uint32_t table_off, uint16_t count,
                              uint16_t idx, char *out, size_t out_sz)
{
    if (out_sz == 0U) {
        return false;
    }
    out[0] = '\0';
    if (idx >= count) {
        return false;
    }
    uint16_t rel_off = 0U;
    if (fseek(fp, (long)(table_off + (uint32_t)idx * 2U), SEEK_SET) != 0) {
        return false;
    }
    if (fread(&rel_off, 1U, 2U, fp) != 2U) {
        return false;
    }
    if (fseek(fp, (long)(table_off + (uint32_t)rel_off), SEEK_SET) != 0) {
        return false;
    }
    size_t n = fread(out, 1U, out_sz - 1U, fp);
    out[n] = '\0';
    return true;
}

static bool is_on_air(const eibi_record_t *r, int minute_utc, int dow_mon0)
{
    if (minute_utc < 0) {
        return true; // Clock unset: list all stations on frequency
    }
    uint16_t s = rec_start(r);
    uint16_t e = rec_end(r);
    uint8_t days = rec_days(r);
    int d = ((dow_mon0 % 7) + 7) % 7;
    bool today = (days & (1U << d)) != 0U;
    if (s == 0U && e >= 1440U) {
        return today;
    }
    if (s <= e) {
        return today && minute_utc >= (int)s && minute_utc < (int)e;
    }
    // Broadcast spans UTC midnight (e.g. 2200-0200)
    if (today && minute_utc >= (int)s) {
        return true;
    }
    int yesterday = (d + 6) % 7;
    return ((days & (1U << yesterday)) != 0U) && minute_utc < (int)e;
}

bool eibi_read_status(const char *path, eibi_status_t *out)
{
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
        strcpy(out->season, "--");
    }
    if (path == NULL || out == NULL) {
        return false;
    }
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }
    eibi_trailer_t tr;
    bool ok = read_trailer(fp, &tr, NULL);
    fclose(fp);
    if (!ok) {
        return false;
    }
    out->available = true;
    out->records = tr.records;
    memcpy(out->season, tr.season, EIBI_SEASON_MAX);
    out->season[EIBI_SEASON_MAX] = '\0';
    if (out->season[0] == '\0') {
        strcpy(out->season, "?");
    }
    memcpy(out->updated, tr.updated, EIBI_UPDATED_MAX);
    out->updated[EIBI_UPDATED_MAX] = '\0';
    return true;
}

size_t eibi_lookup_file(const char *path, uint16_t freq_khz,
                        int minute_utc, int dow_mon0,
                        eibi_match_t *out, size_t max_out)
{
    if (path == NULL || out == NULL || max_out == 0U || freq_khz == 0U) {
        return 0U;
    }
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return 0U;
    }
    eibi_trailer_t tr;
    if (!read_trailer(fp, &tr, NULL) || tr.records == 0U) {
        fclose(fp);
        return 0U;
    }

    uint32_t lo = 0U;
    uint32_t hi = tr.records;
    eibi_record_t r;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2U;
        if (!read_record(fp, mid, &r)) {
            fclose(fp);
            return 0U;
        }
        if (r.freq < freq_khz) {
            lo = mid + 1U;
        } else {
            hi = mid;
        }
    }

    size_t count = 0U;
    for (uint32_t i = lo; i < tr.records && count < max_out; i++) {
        if (!read_record(fp, i, &r) || r.freq != freq_khz) {
            break;
        }
        if (!is_on_air(&r, minute_utc, dow_mon0)) {
            continue;
        }
        eibi_match_t *m = &out[count];
        memset(m, 0, sizeof(*m));
        (void)read_table_string(fp, tr.tables[EIBI_TBL_NAME], tr.counts[EIBI_TBL_NAME],
                                r.name, m->name, sizeof(m->name));
        (void)read_table_string(fp, tr.tables[EIBI_TBL_ITU], tr.counts[EIBI_TBL_ITU],
                                r.itu, m->itu, sizeof(m->itu));
        (void)read_table_string(fp, tr.tables[EIBI_TBL_LANG], tr.counts[EIBI_TBL_LANG],
                                rec_lang(&r), m->lang, sizeof(m->lang));
        (void)read_table_string(fp, tr.tables[EIBI_TBL_TGT], tr.counts[EIBI_TBL_TGT],
                                r.tgt, m->tgt, sizeof(m->tgt));
        m->start_min = rec_start(&r);
        m->end_min = rec_end(&r);
        count++;
    }

    fclose(fp);
    return count;
}

void eibi_format_window(uint16_t start_min, uint16_t end_min, char *buf, size_t len)
{
    if (buf == NULL || len == 0U) {
        return;
    }
    if (start_min == 0U && end_min >= 1440U) {
        snprintf(buf, len, "24h UTC");
        return;
    }
    snprintf(buf, len, "%02u%02u-%02u%02u",
             (unsigned)(start_min / 60U), (unsigned)(start_min % 60U),
             (unsigned)(end_min / 60U), (unsigned)(end_min % 60U));
}
