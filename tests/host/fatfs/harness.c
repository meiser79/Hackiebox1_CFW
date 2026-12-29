/*
 * Host test of the free space of the card (ff.c with a FAT32 card in memory):
 * once counted, it is known at the next start.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "diskio.h"
#include "sdfiles.h"

enum
{
    RESERVED = 32,
    CLUSTERS = 70000, /* one sector each: enough for FAT32 */
    FAT = (CLUSTERS + 2 + 127) / 128,
    DATA = RESERVED + 2 * FAT,
    SECTORS = DATA + CLUSTERS,
    USED = 5000, /* besides the root directory */
};

static uint8_t *card;
static unsigned reads, writes;
static bool broken; /* reads fail */
static int failures;

DSTATUS disk_initialize(BYTE d) { return 0; }
DSTATUS disk_status(BYTE d) { return 0; }
DRESULT disk_read(BYTE d, BYTE *b, LBA_t s, UINT n)
{
    reads += n;
    if (broken)
    {
        return RES_ERROR;
    }
    memcpy(b, card + s * 512u, n * 512u);
    return RES_OK;
}
DRESULT disk_write(BYTE d, const BYTE *b, LBA_t s, UINT n)
{
    memcpy(card + s * 512u, b, n * 512u);
    writes += n;
    return RES_OK;
}
DRESULT disk_ioctl(BYTE d, BYTE c, void *b) { return RES_OK; }
DWORD get_fattime(void) { return 0; }
int ff_mutex_create(int v) { return 1; }
void ff_mutex_delete(int v) {}
int ff_mutex_take(int v) { return 1; }
void ff_mutex_give(int v) {}
uint32_t ff_tb_journal_sector(void) { return 0xFFFFFFFF; }
void ff_tb_mounted(uint32_t s) {}

static void put(uint32_t sector, unsigned at, uint32_t v, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
    {
        card[sector * 512u + at + i] = (uint8_t)(v >> 8 * i);
    }
}

/* count: what the card says of its free space; info: with an FSInfo sector */
static void format(uint32_t count, bool info)
{
    memset(card, 0, SECTORS * 512u);
    memcpy(card, "\xEB\x58\x90MSDOS5.0", 11);
    put(0, 11, 512, 2);
    put(0, 13, 1, 1);
    put(0, 14, RESERVED, 2);
    put(0, 16, 2, 1);
    put(0, 21, 0xF8, 1);
    put(0, 32, SECTORS, 4);
    put(0, 36, FAT, 4);
    put(0, 44, 2, 4);
    put(0, 48, 1, 2);
    memcpy(card + 82, "FAT32   ", 8);
    put(0, 510, 0xAA55, 2);
    if (info)
    {
        put(1, 0, 0x41615252, 4);
        put(1, 484, 0x61417272, 4);
        put(1, 488, count, 4);
        put(1, 492, 0xFFFFFFFF, 4);
        put(1, 510, 0xAA55, 2);
    }
    for (unsigned c = 0; c < 3 + USED; c++)
    {
        put(RESERVED, 4 * c, 0x0FFFFFFF, 4);
        put(RESERVED + FAT, 4 * c, 0x0FFFFFFF, 4);
    }
}

static void check(const char *what, bool ok)
{
    printf("  %s: %s\n", ok ? "ok" : "FAIL", what);
    failures += !ok;
}

static FATFS fs;

static uint32_t start(void)
{
    uint32_t total, free_mb = 0;
    memset(&fs, 0, sizeof fs);
    f_mount(NULL, "", 0);
    check("the card mounts", f_mount(&fs, "", 1) == FR_OK && sd_usage(&total, &free_mb));
    return free_mb;
}

static void counted(const char *what, uint32_t count, bool info)
{
    const DWORD want = CLUSTERS - 1 - USED;
    const uint32_t mb = want / 2048;
    FATFS *p;
    DWORD n = 0;
    printf("%s\n", what);
    format(count, info);
    check("the free space is not known", start() == SD_FREE_UNKNOWN);
    reads = writes = 0;
    check("counting finds it", f_getfree("", &n, &p) == FR_OK && n == want && reads >= FAT);
    check("one sector is written", writes == 1);
    check("the next start knows it", start() == mb);
    reads = writes = 0;
    check("without counting again", f_getfree("", &n, &p) == FR_OK && n == want && !reads && !writes);
    FIL f;
    UINT bw;
    static uint8_t block[4096];
    bool ok = f_open(&f, "NEW", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK;
    for (int i = 0; ok && i < 1024; i++)
    {
        ok = f_write(&f, block, sizeof block, &bw) == FR_OK && bw == sizeof block;
    }
    check("4 MB are written", ok && f_close(&f) == FR_OK);
    check("they are missing at the next start", start() == (want - 8192) / 2048);
}

static bool write_file(const char *name, unsigned blocks)
{
    static uint8_t block[4096];
    FIL f;
    UINT bw;
    bool ok = f_open(&f, name, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK;
    while (ok && blocks--)
    {
        ok = f_write(&f, block, sizeof block, &bw) == FR_OK && bw == sizeof block;
    }
    return ok && f_close(&f) == FR_OK;
}

static uint32_t free_now(void)
{
    uint32_t total, free_mb = 0;
    sd_usage(&total, &free_mb);
    return free_mb;
}

static void in_steps(void)
{
    const DWORD want = CLUSTERS - 1 - USED;
    unsigned steps = 1, most = 0;
    printf("the idle box counts in steps\n");
    format(0xFFFFFFFF, true);
    start();
    reads = 0;
    while (sd_count_step(64))
    {
        most = reads > most ? reads : most;
        reads = 0;
        steps++;
    }
    check("64 sectors at most per step", most == 64 && steps == (FAT + 63) / 64);
    check("the count is right", fs.free_clst == want && free_now() == want / 2048);
    reads = writes = 0;
    check("nothing more to do", !sd_count_step(64) && !reads && !writes);
    check("the next start knows it", start() == want / 2048);

    printf("a file written during the count\n");
    format(0xFFFFFFFF, true);
    start();
    check("the count has begun", sd_count_step(64) && sd_count_step(64));
    check("4 MB are written", write_file("NEW", 1024));
    while (sd_count_step(64))
    {
    }
    check("they are missing", fs.free_clst == want - 8192);
    check("and deleted during the next count", (fs.free_clst = 0xFFFFFFFF, sd_count_step(64)) && f_unlink("NEW") == FR_OK);
    while (sd_count_step(64))
    {
    }
    check("they are back", fs.free_clst == want);

    printf("a card that cannot be read\n");
    format(0xFFFFFFFF, true);
    start();
    sd_count_step(64);
    broken = true;
    check("the count ends", !sd_count_step(64));
    reads = 0;
    check("and is not tried again", !sd_count_step(64) && !reads && free_now() == SD_FREE_UNKNOWN);
    broken = false;
    start();
    check("before the next start", sd_count_step(64));
}

int main(void)
{
    card = malloc(SECTORS * 512u);
    counted("a card that does not know its free space", 0xFFFFFFFF, true);
    counted("a card without this information", 0, false);
    in_steps();
    printf("%d failure(s)\n", failures);
    return failures != 0;
}
