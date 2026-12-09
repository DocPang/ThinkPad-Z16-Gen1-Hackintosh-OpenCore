/* SPDX-License-Identifier: MIT */
/* Embed upstream linux-firmware beige_goby_*.bin containers whole & byte-exact. */

#define N24_BLOB(sym, file)                    \
    .const;                                    \
    .p2align 12;                               \
    .globl _ ## sym ## _file;                  \
_ ## sym ## _file:                             \
    .incbin file;                              \
_ ## sym ## _file_end:;                        \
    .p2align 3;                                \
    .globl _ ## sym ## _file_len;              \
_ ## sym ## _file_len:                         \
    .long _ ## sym ## _file_end - _ ## sym ## _file

N24_BLOB(bg_ce,   "beige_goby_ce.bin")
N24_BLOB(bg_pfp,  "beige_goby_pfp.bin")
N24_BLOB(bg_me,   "beige_goby_me.bin")
N24_BLOB(bg_mec,  "beige_goby_mec.bin")
N24_BLOB(bg_rlc,  "beige_goby_rlc.bin")
N24_BLOB(bg_sdma, "beige_goby_sdma.bin")
N24_BLOB(bg_smc,  "beige_goby_smc.bin")
N24_BLOB(bg_sos,  "beige_goby_sos.bin")
N24_BLOB(bg_ta,   "beige_goby_ta.bin")
N24_BLOB(n24_vbios, "6500m-vbios.rom")
