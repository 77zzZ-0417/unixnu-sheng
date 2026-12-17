// SPDX-License-Identifier: BSD-2-Clause-Patent
// Xiaomi Pad 6S Pro (sheng / SM8550) USB-C DisplayPort Alt-Mode driver interface (Phase 1: AUX/DPCD/EDID).
#ifndef SHENG_DP_H
#define SHENG_DP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void sheng_dp_probe(void);
uint32_t sheng_dp_altmode_start(uint8_t *out);
uint32_t sheng_dp_altmode_receive(const uint8_t *data, uint32_t length, uint8_t *out);
size_t sheng_dp_format_report(char *out, size_t capacity);
int sheng_dp_control(int set, int value);

#ifdef __cplusplus
}
#endif

#endif // SHENG_DP_H
