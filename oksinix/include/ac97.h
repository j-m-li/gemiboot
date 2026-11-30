/* SPDX-License-Identifier: CC0-1.0 */
/*
 * Public Domain (CC0 1.0 Universal)
 * Oksinix x86 32-bit kernel - Intel ICH AC'97 Audio Driver
 */

#ifndef OKSINIX_AC97_H
#define OKSINIX_AC97_H

#include "types.h"

struct ac97_info {
    bool_t   present;
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t nambar;
    uint16_t nabmbar;
    uint32_t codec_vendor_id;
    bool_t   vra_supported;
    uint32_t sample_rate;
    uint32_t frames_played;
};

int     ac97_init(void);
bool_t  ac97_is_ready(void);
void    ac97_get_info(struct ac97_info *out);
void    ac97_reset_stream(void);
int32_t ac97_write_pcm_u8_8k(const uint8_t *samples, uint32_t len, uint32_t channels);
void    ac97_drain(void);

#endif /* OKSINIX_AC97_H */
