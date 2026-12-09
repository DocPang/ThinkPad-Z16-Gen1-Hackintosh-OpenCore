/* SPDX-License-Identifier: MIT */
/* n24_fwhdr.h - freestanding AMD firmware container slicer for Navi 24 (Beige Goby).
 *
 * Parses standard amdgpu_ucode.h container headers:
 *   - common_firmware_header (all beige_goby_*.bin)
 *   - rlc_firmware_header_v2_2+ (beige_goby_rlc.bin is v2.4, IP 10.3)
 *   - psp_firmware_header_v1_3 (beige_goby_sos.bin: sysdrv, sos, toc, kdb, spl)
 */
#ifndef N24_FWHDR_H
#define N24_FWHDR_H

#include <stdint.h>

#define N24_FW_O_SIZE_BYTES         0x00u
#define N24_FW_O_HEADER_SIZE_BYTES  0x04u
#define N24_FW_O_HEADER_VER_MAJOR   0x08u
#define N24_FW_O_HEADER_VER_MINOR   0x0au
#define N24_FW_O_IP_VER_MAJOR       0x0cu
#define N24_FW_O_IP_VER_MINOR       0x0eu
#define N24_FW_O_UCODE_VERSION      0x10u
#define N24_FW_O_UCODE_SIZE_BYTES   0x14u
#define N24_FW_O_UCODE_ARRAY_OFFSET 0x18u
#define N24_FW_COMMON_LEN           0x20u

#define N24_FW_RLC_V2_0  (N24_FW_COMMON_LEN + 18u * 4u) /* 0x68 */
#define N24_FW_RLC_V2_1  (N24_FW_RLC_V2_0   + 13u * 4u) /* 0x9c */
#define N24_FW_RLC_V2_2  (N24_FW_RLC_V2_1   +  4u * 4u) /* 0xac */

#define N24_FW_OK            0
#define N24_FW_E_NULL        1
#define N24_FW_E_SHORT       2
#define N24_FW_E_HDRSIZE     3
#define N24_FW_E_ZEROSIZE    4
#define N24_FW_E_OFF_IN_HDR  5
#define N24_FW_E_OVERRUN     6
#define N24_FW_E_OVERFLOW    7
#define N24_FW_E_BAD_SUB     8
#define N24_FW_E_BAD_VER     9
#define N24_FW_E_BAD_IP     10
#define N24_FW_E_NO_OUT     11

#define N24_RLC_SRLIST_CNTL        0
#define N24_RLC_SRLIST_GPM         1
#define N24_RLC_SRLIST_SRM         2
#define N24_RLC_LX6_IRAM           3
#define N24_RLC_LX6_DRAM           4
#define N24_RLC_GLOBAL_TAP_DELAYS  5
#define N24_RLC_SE0_TAP_DELAYS     6
#define N24_RLC_SUB_COUNT          7

#define N24_PSP_SYSDRV       0
#define N24_PSP_SOS          1
#define N24_PSP_TOC          2
#define N24_PSP_KDB          3
#define N24_PSP_SPL          4
#define N24_PSP_SUB_COUNT    5

static inline uint32_t n24_u32(const uint8_t *p, uint32_t off) {
    return (uint32_t)p[off]
         | ((uint32_t)p[off + 1u] << 8)
         | ((uint32_t)p[off + 2u] << 16)
         | ((uint32_t)p[off + 3u] << 24);
}

static inline uint16_t n24_u16(const uint8_t *p, uint32_t off) {
    return (uint16_t)((uint32_t)p[off] | ((uint32_t)p[off + 1u] << 8));
}

static inline int n24_check_range(uint32_t file_len, uint32_t hdr_len,
                                  uint32_t off, uint32_t size) {
    if (size == 0u) return N24_FW_E_ZEROSIZE;
    if (off < hdr_len) return N24_FW_E_OFF_IN_HDR;
    if (off > 0xFFFFFFFFu - size) return N24_FW_E_OVERFLOW;
    if (off + size > file_len) return N24_FW_E_OVERRUN;
    return N24_FW_OK;
}

static inline int n24_fw_payload(const uint8_t *file, uint32_t file_len,
                                 uint32_t *out_off, uint32_t *out_size,
                                 uint32_t *out_ver) {
    if (!file) return N24_FW_E_NULL;
    if (!out_off || !out_size) return N24_FW_E_NO_OUT;
    if (file_len < N24_FW_COMMON_LEN) return N24_FW_E_SHORT;

    uint32_t hdr_len = n24_u32(file, N24_FW_O_HEADER_SIZE_BYTES);
    if (hdr_len < N24_FW_COMMON_LEN || hdr_len > file_len) return N24_FW_E_HDRSIZE;

    uint32_t off  = n24_u32(file, N24_FW_O_UCODE_ARRAY_OFFSET);
    uint32_t size = n24_u32(file, N24_FW_O_UCODE_SIZE_BYTES);
    int rc = n24_check_range(file_len, hdr_len, off, size);
    if (rc != N24_FW_OK) return rc;

    *out_off  = off;
    *out_size = size;
    if (out_ver) *out_ver = n24_u32(file, N24_FW_O_UCODE_VERSION);
    return N24_FW_OK;
}

static inline int n24_fw_rlc_sub(const uint8_t *file, uint32_t file_len,
                                 int which,
                                 uint32_t *out_off, uint32_t *out_size) {
    if (!file) return N24_FW_E_NULL;
    if (!out_off || !out_size) return N24_FW_E_NO_OUT;
    if (which < 0 || which >= N24_RLC_SUB_COUNT) return N24_FW_E_BAD_SUB;
    if (file_len < N24_FW_RLC_V2_2) return N24_FW_E_SHORT;

    uint16_t hmaj = n24_u16(file, N24_FW_O_HEADER_VER_MAJOR);
    uint16_t hmin = n24_u16(file, N24_FW_O_HEADER_VER_MINOR);
    if (hmaj != 2u || hmin < 2u) return N24_FW_E_BAD_VER;

    uint16_t imaj = n24_u16(file, N24_FW_O_IP_VER_MAJOR);
    uint16_t imin = n24_u16(file, N24_FW_O_IP_VER_MINOR);
    if (imaj != 10u || imin != 3u) return N24_FW_E_BAD_IP;

    static const uint32_t size_at[N24_RLC_SUB_COUNT] = {
        N24_FW_RLC_V2_0 + 12u,
        N24_FW_RLC_V2_0 + 28u,
        N24_FW_RLC_V2_0 + 44u,
        N24_FW_RLC_V2_1 +  0u,
        N24_FW_RLC_V2_1 +  8u,
        0xccu, /* rlc_firmware_header_v2_4.global_tap_delays_ucode_size_bytes */
        0xd4u, /* rlc_firmware_header_v2_4.se0_tap_delays_ucode_size_bytes */
    };
    static const uint32_t off_at[N24_RLC_SUB_COUNT] = {
        N24_FW_RLC_V2_0 + 16u,
        N24_FW_RLC_V2_0 + 32u,
        N24_FW_RLC_V2_0 + 48u,
        N24_FW_RLC_V2_1 +  4u,
        N24_FW_RLC_V2_1 + 12u,
        0xd0u, /* rlc_firmware_header_v2_4.global_tap_delays_ucode_offset_bytes */
        0xd8u, /* rlc_firmware_header_v2_4.se0_tap_delays_ucode_offset_bytes */
    };

    uint32_t hdr_len = n24_u32(file, N24_FW_O_HEADER_SIZE_BYTES);
    uint32_t min_hdr = (which >= N24_RLC_GLOBAL_TAP_DELAYS) ? 0xdcu : N24_FW_RLC_V2_2;
    if (hdr_len < min_hdr || hdr_len > file_len) return N24_FW_E_HDRSIZE;

    uint32_t size = n24_u32(file, size_at[which]);
    uint32_t off  = n24_u32(file, off_at[which]);
    int rc = n24_check_range(file_len, hdr_len, off, size);
    if (rc != N24_FW_OK) return rc;

    *out_off  = off;
    *out_size = size;
    return N24_FW_OK;
}

/* Slice psp_firmware_header_v1_3 (beige_goby_sos.bin).
 * All sub-image offsets in v1.3 are relative to ucode_array_offset_bytes (0x100). */
static inline int n24_fw_psp_sub(const uint8_t *file, uint32_t file_len,
                                 int which,
                                 uint32_t *out_off, uint32_t *out_size) {
    if (!file) return N24_FW_E_NULL;
    if (!out_off || !out_size) return N24_FW_E_NO_OUT;
    if (which < 0 || which >= N24_PSP_SUB_COUNT) return N24_FW_E_BAD_SUB;
    if (file_len < 0x50u) return N24_FW_E_SHORT;

    uint16_t hmaj = n24_u16(file, N24_FW_O_HEADER_VER_MAJOR);
    uint16_t hmin = n24_u16(file, N24_FW_O_HEADER_VER_MINOR);
    if (hmaj != 1u || hmin < 3u) return N24_FW_E_BAD_VER;

    uint32_t hdr_len = n24_u32(file, N24_FW_O_HEADER_SIZE_BYTES);
    uint32_t base    = n24_u32(file, N24_FW_O_UCODE_ARRAY_OFFSET);
    if (hdr_len < 0x50u || hdr_len > file_len || base < hdr_len) return N24_FW_E_HDRSIZE;

    uint32_t rel_off = 0, size = 0;
    switch (which) {
        case N24_PSP_SYSDRV:
            rel_off = 0u;
            size    = n24_u32(file, 0x24u); /* sos_offset_bytes == sysdrv size */
            break;
        case N24_PSP_SOS:
            rel_off = n24_u32(file, 0x24u);
            size    = n24_u32(file, 0x28u);
            break;
        case N24_PSP_TOC:
            rel_off = n24_u32(file, 0x30u);
            size    = n24_u32(file, 0x34u);
            break;
        case N24_PSP_KDB:
            rel_off = n24_u32(file, 0x3cu);
            size    = n24_u32(file, 0x40u);
            break;
        case N24_PSP_SPL:
            rel_off = n24_u32(file, 0x48u);
            size    = n24_u32(file, 0x4cu);
            break;
        default:
            return N24_FW_E_BAD_SUB;
    }

    if (base > 0xFFFFFFFFu - rel_off) return N24_FW_E_OVERFLOW;
    uint32_t off = base + rel_off;
    int rc = n24_check_range(file_len, hdr_len, off, size);
    if (rc != N24_FW_OK) return rc;

    *out_off  = off;
    *out_size = size;
    return N24_FW_OK;
}

#endif /* N24_FWHDR_H */
