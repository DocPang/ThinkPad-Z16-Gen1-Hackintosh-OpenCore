/* SPDX-License-Identifier: MIT */
/* Host unit test for Navi24GPU firmware slicing against real beige_goby_*.bin files. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

#include "n24_fwhdr.h"

static uint8_t *load_file(const char *path, uint32_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    assert(sz > 0 && sz < 16 * 1024 * 1024);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    assert(buf != NULL);
    assert(fread(buf, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    *out_len = (uint32_t)sz;
    return buf;
}

int main(void) {
    const char *dir = N24_FW_DIR;
    char path[512];

    struct {
        const char *name;
        uint32_t expect_off;
        uint32_t expect_sz;
    } main_cases[] = {
        { "beige_goby_ce.bin",   0x100, 0x40380 },
        { "beige_goby_pfp.bin",  0x100, 0x40400 },
        { "beige_goby_me.bin",   0x100, 0x40400 },
        { "beige_goby_mec.bin",  0x100, 0x41680 },
        { "beige_goby_rlc.bin",  0x100, 0x06200 },
        { "beige_goby_sdma.bin", 0x100, 0x08400 },
        { "beige_goby_smc.bin",  0x100, 0x3b200 },
        { "beige_goby_sos.bin",  0x100, 0x323a0 },
        { "beige_goby_ta.bin",   0x100, 0x3f400 },
    };

    for (size_t i = 0; i < sizeof(main_cases) / sizeof(main_cases[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", dir, main_cases[i].name);
        uint32_t len = 0, off = 0, sz = 0, ver = 0;
        uint8_t *buf = load_file(path, &len);
        int rc = n24_fw_payload(buf, len, &off, &sz, &ver);
        assert(rc == N24_FW_OK);
        assert(off == main_cases[i].expect_off);
        assert(sz == main_cases[i].expect_sz);
        printf("  OK main %-20s off=0x%x size=0x%x ver=0x%08x\n",
               main_cases[i].name, off, sz, ver);
        free(buf);
    }

    /* Verify all 5 RLC v2.4 sub-images */
    {
        snprintf(path, sizeof(path), "%s/beige_goby_rlc.bin", dir);
        uint32_t len = 0;
        uint8_t *buf = load_file(path, &len);
        struct { int id; const char *label; uint32_t off; uint32_t sz; } subs[] = {
            { N24_RLC_SRLIST_CNTL, "srlist_cntl", 0x6300,  0x00250 },
            { N24_RLC_SRLIST_GPM,  "srlist_gpm",  0x6550,  0x00600 },
            { N24_RLC_SRLIST_SRM,  "srlist_srm",  0x6b50,  0x047d8 },
            { N24_RLC_LX6_IRAM,    "lx6_iram",    0xb328,  0x10200 },
            { N24_RLC_LX6_DRAM,    "lx6_dram",    0x1b528, 0x04200 },
        };
        for (size_t i = 0; i < 5; i++) {
            uint32_t off = 0, sz = 0;
            int rc = n24_fw_rlc_sub(buf, len, subs[i].id, &off, &sz);
            assert(rc == N24_FW_OK);
            assert(off == subs[i].off && sz == subs[i].sz);
            printf("  OK rlc  %-20s off=0x%x size=0x%x\n", subs[i].label, off, sz);
        }
        free(buf);
    }

    /* Verify all 5 PSP v1.3 sub-images */
    {
        snprintf(path, sizeof(path), "%s/beige_goby_sos.bin", dir);
        uint32_t len = 0;
        uint8_t *buf = load_file(path, &len);
        struct { int id; const char *label; uint32_t off; uint32_t sz; } subs[] = {
            { N24_PSP_SYSDRV, "sysdrv", 0x00100, 0x1c790 },
            { N24_PSP_SOS,    "sos",    0x1c890, 0x14350 },
            { N24_PSP_TOC,    "toc",    0x30be0, 0x00600 },
            { N24_PSP_KDB,    "kdb",    0x311e0, 0x00f20 },
            { N24_PSP_SPL,    "spl",    0x32100, 0x003a0 },
        };
        for (size_t i = 0; i < 5; i++) {
            uint32_t off = 0, sz = 0;
            int rc = n24_fw_psp_sub(buf, len, subs[i].id, &off, &sz);
            assert(rc == N24_FW_OK);
            assert(off == subs[i].off && sz == subs[i].sz);
            printf("  OK psp  %-20s off=0x%x size=0x%x\n", subs[i].label, off, sz);
        }
        free(buf);
    }

    /* Negative bounds checks */
    {
        uint32_t off = 0, sz = 0;
        uint8_t tiny[4] = {0};
        assert(n24_fw_payload(NULL, 0, &off, &sz, NULL) == N24_FW_E_NULL);
        assert(n24_fw_payload(tiny, sizeof(tiny), &off, &sz, NULL) == N24_FW_E_SHORT);
        assert(n24_fw_rlc_sub(tiny, sizeof(tiny), 99, &off, &sz) == N24_FW_E_BAD_SUB);
        assert(n24_fw_psp_sub(tiny, sizeof(tiny), 99, &off, &sz) == N24_FW_E_BAD_SUB);
    }

    printf("ALL 19 NAVI 24 FIRMWARE SLICE & BOUNDS TESTS PASSED\n");
    return 0;
}
