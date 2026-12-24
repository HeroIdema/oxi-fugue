/* The SDK's storage calls on an array that behaves like the flash: writing only clears bits, erasing is limited. */
#include <assert.h>
#include <string.h>
#include "storage.h"
#define FLASH_SIZE (8u << 20)
static uint8_t flash[FLASH_SIZE];
static int erases_left = 32, erases, power = -1;    /* power: writes and erases until it fails, -1 never */
static void (*interrupt)(void);                     /* called in the middle of every flash call */
static void busy(void) { if (interrupt) interrupt(); }
static bool powered(void) { if (!power) return false; if (power > 0) power--; return true; }
bool storage_init(void) { return true; }
uint32_t storage_size(void) { return FLASH_SIZE; }
void storage_read(uint32_t a, void *b, size_t n) { assert(a + n <= FLASH_SIZE); memcpy(b, flash + a, n); busy(); }
bool storage_write(uint32_t a, const void *d, size_t n)
{
    assert(a >= FLASH_SIZE - 16 * 8192 && a + n <= FLASH_SIZE);
    busy();
    if (powered()) for (size_t i = 0; i < n; i++) flash[a + i] &= ((const uint8_t *)d)[i];
    return true;
}
bool storage_erase(uint32_t a, size_t n)
{
    assert(a >= FLASH_SIZE - 16 * 8192 && a % 4096 == 0 && n == 4096);
    if (!erases_left) return false;
    erases_left--; erases++;
    busy();
    if (powered()) memset(flash + a, 0xFF, n);
    return true;
}
