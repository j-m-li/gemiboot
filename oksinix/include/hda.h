/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix x86 32-bit kernel - Intel High Definition Audio (HDA) Driver
 */

#ifndef OKSINIX_HDA_H
#define OKSINIX_HDA_H

#include "types.h"

struct hda_info {
    bool_t   present;
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint32_t bar0_mmio;
    uint8_t  codec_addr;
    uint32_t codec_vendor_id;
    uint8_t  afg_nid;
    uint8_t  dac_count;
    uint8_t  pin_count;
    uint32_t frames_played;
};

int     hda_init(void);
bool_t  hda_is_ready(void);
void    hda_get_info(struct hda_info *out);
void    hda_reset_stream(void);
int32_t hda_write_pcm_u8_8k(const uint8_t *samples, uint32_t len, uint32_t channels);
void    hda_drain(void);

#endif /* OKSINIX_HDA_H */
