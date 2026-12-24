#include "saves.h"

#include <stddef.h>
#include <string.h>

#include "storage.h"
#include "ui.h"

#define MAGIC       0x55475546u     /* "FUGU" */
#define VERSION     1               /* change it only when older saves can't be read any more */
#define SLOT_SIZE   (2 * STORAGE_SECTOR_SIZE)

/* As stored. New fields go at the end: an older, shorter save then loads with zeros there. */
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    uint32_t order;                 /* counts up with every save: the highest is the newest */
    uint32_t crc;                   /* of the rest, and the fields above */

    uint16_t bpm;
    uint8_t external, clock_out, ports, root, scale, octave, density, spare;
    struct {
        uint8_t on, own, division, direction;
        int8_t transpose, octave;
        uint8_t channel, gate, velocity, cc[CCS], spare;
        int16_t cc_value[CCS];
    } heads[HEADS];
    struct {
        uint8_t length, spare;
        uint16_t steps[STEPS_MAX];
    } patterns[PATTERNS];
    uint8_t locks[HEADS][STEPS_MAX][LOCKS];

    /* since v0.3; 0 means the default */
    uint8_t levels[PATTERNS][STEPS_MAX];
    uint8_t swing[HEADS], style, what, accents, spare2;
    uint8_t jump[HEADS];
} save_t;
_Static_assert(sizeof(save_t) <= SLOT_SIZE, "a save must fit its slot");
_Static_assert(offsetof(save_t, levels) == 5500, "saves from v0.2 end here");

static bool available;
static uint32_t base;               /* of slot 0 */
static slot_t slots[SLOTS];
static uint32_t orders[SLOTS];
static int current = -1;

static save_t buffer;               /* being written or read */
static save_t before;               /* for undoing a load */
static bool can_undo;

static int job = -1;                /* the slot being written */
static uint32_t job_at;             /* sectors erased, then bytes written */
static bool job_erasing;

/* ---- Between the app and a save ---- */

static uint32_t crc32(uint32_t crc, const void *data, size_t len)
{
    const uint8_t *p = data;
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
    }
    return ~crc;
}

static uint32_t checksum(const save_t *s)
{
    uint32_t crc = crc32(0, s, offsetof(save_t, crc));
    return crc32(crc, &s->bpm, s->size - offsetof(save_t, bpm));
}

static void take(save_t *s)
{
    const fugue_t *f = &app.f;
    memset(s, 0, sizeof(*s));
    s->magic = MAGIC;
    s->version = VERSION;
    s->size = sizeof(*s);
    s->bpm = app.tempo.bpm;
    s->external = app.tempo.external;
    s->clock_out = app.clock_out;
    s->ports = app.ports;
    s->root = f->root;
    s->scale = f->scale;
    s->octave = f->octave;
    s->density = f->density;
    s->style = f->style;
    s->what = f->what;
    s->accents = f->accents;
    for (int i = 0; i < HEADS; i++) {
        const head_t *h = &f->heads[i];
        s->heads[i].on = h->on;
        s->heads[i].own = h->own;
        s->heads[i].division = h->division;
        s->heads[i].direction = h->direction;
        s->heads[i].transpose = h->transpose;
        s->heads[i].octave = h->octave;
        s->heads[i].channel = h->channel;
        s->heads[i].gate = h->gate;
        s->heads[i].velocity = h->velocity;
        s->swing[i] = h->swing;
        s->jump[i] = h->jump;
        memcpy(s->heads[i].cc, h->cc, sizeof(h->cc));
        memcpy(s->heads[i].cc_value, h->cc_value, sizeof(h->cc_value));
        memcpy(s->locks[i], h->locks, sizeof(h->locks));
    }
    for (int i = 0; i < PATTERNS; i++) {
        s->patterns[i].length = f->patterns[i].length;
        memcpy(s->patterns[i].steps, f->patterns[i].steps, sizeof(f->patterns[i].steps));
        memcpy(s->levels[i], f->patterns[i].levels, sizeof(s->levels[i]));
    }
}

static int in(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The slow part of checking a save, done before apply() so that one is quick. */
static void check_locks(save_t *s)
{
    for (int i = 0; i < HEADS; i++)
        for (int step = 0; step < STEPS_MAX; step++)
            for (int l = 0; l < LOCKS; l++) {
                uint8_t *v = &s->locks[i][step][l];
                if (*v) *v = fugue_lock_byte(l, *v - LOCK_ZERO);
            }
}

/* Keeps playing, unless the clock changes hands. Everything is forced into range, the locks by check_locks(). */
static void apply(const save_t *s)
{
    fugue_t *f = &app.f;
    if ((s->external != 0) != app.tempo.external) app_stop();
    for (int i = 0; i < HEADS; i++) fugue_set_on(f, i, false);     /* ends its notes, on the old channel and ports */

    app.tempo.bpm = (uint16_t)in(s->bpm, 20, 300);
    app.tempo.external = s->external != 0;
    app.clock_out = s->clock_out != 0;
    app.ports = (uint8_t)in(s->ports, 0, PORTS_COUNT - 1);
    f->root = (uint8_t)in(s->root, 0, 11);
    f->scale = (uint8_t)in(s->scale, 0, SCALE_COUNT - 1);
    f->octave = (uint8_t)in(s->octave, 0, 7);
    f->density = (uint8_t)in(s->density, 10, 100);
    f->style = (uint8_t)in(s->style, 0, STYLE_COUNT - 1);
    f->what = (uint8_t)in(s->what, 0, WHAT_COUNT - 1);
    f->accents = s->accents != 0;
    for (int i = 0; i < PATTERNS; i++) {
        int length = in(s->patterns[i].length / PAGE_STEPS * PAGE_STEPS, i == GLOBAL ? PAGE_STEPS : 0, STEPS_MAX);
        f->patterns[i].length = (uint8_t)length;    /* 0: that playhead never had its own */
        memcpy(f->patterns[i].steps, s->patterns[i].steps, sizeof(f->patterns[i].steps));
        for (int step = 0; step < STEPS_MAX; step++) f->patterns[i].levels[step] = (uint8_t)in(s->levels[i][step], 0, 127);
    }
    for (int i = 0; i < HEADS; i++) {
        head_t *h = &f->heads[i];
        h->division = (uint8_t)in(s->heads[i].division, 0, DIV_COUNT - 1);
        h->direction = (uint8_t)in(s->heads[i].direction, 0, DIR_COUNT - 1);
        h->transpose = (int8_t)in(s->heads[i].transpose, -14, 14);
        h->octave = (int8_t)in(s->heads[i].octave, -3, 3);
        h->channel = (uint8_t)in(s->heads[i].channel, 0, 15);
        h->gate = (uint8_t)in(s->heads[i].gate, 5, 100);
        h->jump = (uint8_t)in(s->jump[i], 0, 100);
        h->swing = (uint8_t)in(s->swing[i], SWING_MIN, SWING_MAX);
        h->velocity = (uint8_t)in(s->heads[i].velocity, 1, 127);
        memcpy(h->locks, s->locks[i], sizeof(h->locks));
        for (int c = 0; c < CCS; c++) {
            fugue_set_cc(f, i, c, in(s->heads[i].cc[c], 0, 119));
            fugue_set_cc_value(f, i, c, in(s->heads[i].cc_value[c], CC_OFF, 127));
        }
        fugue_set_own(f, i, s->heads[i].own != 0);
        fugue_set_on(f, i, s->heads[i].on != 0);
    }
}

/* ---- Slots ---- */

static uint32_t address(int slot) { return base + (uint32_t)slot * SLOT_SIZE; }

static bool read_slot(int slot, save_t *s)
{
    storage_read(address(slot), s, sizeof(*s));
    if (s->magic != MAGIC || s->version != VERSION || s->size < offsetof(save_t, bpm) || s->size > sizeof(*s)) return false;
    return s->crc == checksum(s);
}

static void look(int slot)
{
    orders[slot] = 0;
    if (read_slot(slot, &buffer)) {
        slots[slot] = SLOT_USED;
        orders[slot] = buffer.order;
        return;
    }
    slots[slot] = SLOT_EMPTY;
    for (uint32_t at = 0; at < SLOT_SIZE; at += 256) {
        uint8_t page[256];
        storage_read(address(slot) + at, page, sizeof(page));
        for (size_t i = 0; i < sizeof(page); i++)
            if (page[i] != 0xFF) {
                slots[slot] = SLOT_FOREIGN;
                return;
            }
    }
}

bool saves_init(void)
{
    available = storage_init() && storage_size() >= 2 * SLOTS * SLOT_SIZE;
    if (!available) return false;
    base = storage_size() - SLOTS * SLOT_SIZE;
    for (int i = 0; i < SLOTS; i++) look(i);
    return true;
}

slot_t saves_slot(int slot) { return slots[slot]; }

int saves_current(void) { return current; }

int saves_newest(void)
{
    int newest = -1;
    for (int i = 0; i < SLOTS; i++)
        if (slots[i] == SLOT_USED && (newest < 0 || orders[i] > orders[newest])) newest = i;
    return newest;
}

bool saves_start(int slot)
{
    if (!available || job >= 0) return false;
    int newest = saves_newest();
    take(&buffer);
    buffer.order = newest < 0 ? 1 : orders[newest] + 1;
    app_cover(true);
    buffer.crc = checksum(&buffer);
    app_cover(false);
    job = slot;
    job_at = 0;
    job_erasing = true;
    return true;
}

/* A little at a time: one erase, or one page, or reading it back. */
static save_status_t work(void)
{
    if (job_erasing) {
        if (!storage_erase(address(job) + job_at * STORAGE_SECTOR_SIZE, STORAGE_SECTOR_SIZE)) {
            if (job_at) return SAVE_BUSY;       /* half erased: wait for the driver's erase limit to allow the rest */
            job = -1;
            return SAVE_TOO_OFTEN;              /* nothing has changed yet */
        }
        if (++job_at * STORAGE_SECTOR_SIZE >= SLOT_SIZE) {
            job_erasing = false;
            job_at = 0;
        }
        return SAVE_BUSY;
    }
    if (job_at < sizeof(buffer)) {
        size_t n = sizeof(buffer) - job_at < STORAGE_PAGE_SIZE ? sizeof(buffer) - job_at : STORAGE_PAGE_SIZE;
        storage_write(address(job) + job_at, (const uint8_t *)&buffer + job_at, n);
        job_at += n;
        return SAVE_BUSY;
    }
    int slot = job;
    uint32_t order = buffer.order;
    job = -1;
    look(slot);                                 /* reads it back */
    if (slots[slot] != SLOT_USED || orders[slot] != order) return SAVE_FAILED;
    current = slot;
    return SAVE_DONE;
}

save_status_t saves_run(void)
{
    if (job < 0) return SAVE_IDLE;
    app_cover(true);
    save_status_t status = work();
    app_cover(false);
    return status;
}

bool saves_load(int slot)
{
    if (!available || job >= 0 || slots[slot] != SLOT_USED) return false;
    save_t *s = &buffer;
    app_cover(true);
    bool good = read_slot(slot, s);
    if (good) {
        take(&before);      /* play() changes nothing that is saved */
        check_locks(s);
    }
    app_cover(false);
    if (!good) return false;
    if (s->size < sizeof(*s)) memset((uint8_t *)s + s->size, 0, sizeof(*s) - s->size);     /* an older save */
    apply(s);
    current = slot;
    can_undo = true;
    return true;
}

bool saves_undo_load(void)
{
    if (!can_undo || job >= 0) return false;
    app_cover(true);
    take(&buffer);
    app_cover(false);
    apply(&before);
    before = buffer;
    return true;
}
