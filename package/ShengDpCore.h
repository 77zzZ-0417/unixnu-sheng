// SPDX-License-Identifier: BSD-2-Clause-Patent
// Pure-C11/C++17 DisplayPort Alt-Mode, FSA4480/PS5169 mux planner, DPCD/EDID
// parser, and SM8550 hardware constants for Xiaomi Pad 6S Pro (sheng).
//
// SM8550 register bases and offsets verified against mainline Linux:
//   - arch/arm64/boot/dts/qcom/sm8550.dtsi (mdss_dp0 @ 0x0ae90000, usb_dp_qmpphy @ 0x088e8000, i2c_hub_2 @ 0x00988000)
//   - ianchb/sm8550-mainline arch/arm64/boot/dts/qcom/sm8550-xiaomi-sheng.dts (ps5169 @ i2c0 0x28, fsa4480 @ i2c_hub_2 0x42)
//   - drivers/clk/qcom/dispcc-sm8550.c (DISP_CC_MDSS_DPTX0_* & MDSS_GDSC)
//   - drivers/gpu/drm/msm/dp/dp_reg.h
//   - drivers/phy/qualcomm/phy-qcom-qmp-combo.c (sm8550_usb3dpphy_cfg, qmp_combo_offsets_v3, qmp_v4_dp_aux_init)
//   - drivers/soc/qcom/pmic_glink_altmode.c
//   - drivers/usb/typec/mux/fsa4480.c & ps5169.c
// Architecture inspired by breezeczz/UniXNU-caihong (PadDp / PadExternalDisplay).
// Zero kernel dependencies; host-tested by package/tests/sheng_dp_core_host.c.
#ifndef SHENG_DP_CORE_H
#define SHENG_DP_CORE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif

#if defined(KERNEL) || defined(XNU_KERNEL_PRIVATE)
#include <libkern/libkern.h>
#else
#include <stdio.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

// ---- PMIC GLINK AltMode protocol (owner 32780 on PMIC_RTR_ADSP_APPS) ----
#define SHENG_DP_ALTMODE_OWNER          32780u
#define SHENG_DP_ALTMODE_MSG_REQ_RESP   1u
#define SHENG_DP_ALTMODE_MSG_NOTIFY     2u
#define SHENG_DP_ALTMODE_OP_SC8180X_IND 0x13u
#define SHENG_DP_ALTMODE_OP_WRITE_REQ   0x15u
#define SHENG_DP_ALTMODE_OP_NOTIFY_IND  0x16u
#define SHENG_DP_ALTMODE_CMD_PAN_EN     0x10u
#define SHENG_DP_ALTMODE_CMD_PAN_ACK    0x11u
#define SHENG_DP_ALTMODE_REQ_BYTES      24u

#define SHENG_DP_SVID                   0xff01u
#define SHENG_DP_MUX_NO_CONN            0u
#define SHENG_DP_MUX_USB3_ONLY          1u
#define SHENG_DP_MUX_DP4LN              2u
#define SHENG_DP_MUX_USB3_DP            3u
#define SHENG_DP_MUX_TUNNELING          4u

#define SHENG_DP_ORI_NORMAL             0u
#define SHENG_DP_ORI_REVERSE            1u
#define SHENG_DP_ORI_NONE               2u

#define SHENG_DP_PIN_HPD_OUT            0u
#define SHENG_DP_PIN_A                  1u
#define SHENG_DP_PIN_B                  2u
#define SHENG_DP_PIN_C                  3u
#define SHENG_DP_PIN_D                  4u
#define SHENG_DP_PIN_E                  5u
#define SHENG_DP_PIN_F                  6u

// ---- Board I2C Type-C mux / retimer (sheng) ----
// FSA4480 on i2c_hub_2 (0x00988000, shared with ktz8866b backlight @ 0x11)
#define SHENG_FSA4480_I2C_ADDR          0x42u
#define SHENG_FSA4480_REG_DEVICE_ID     0x00u
#define SHENG_FSA4480_REG_SWITCH_ENABLE 0x04u
#define SHENG_FSA4480_REG_SWITCH_SELECT 0x05u
#define SHENG_FSA4480_REG_SWITCH_STAT1  0x07u
#define SHENG_FSA4480_ENABLE_DEVICE     0x80u
#define SHENG_FSA4480_ENABLE_SBU        0x60u
#define SHENG_FSA4480_ENABLE_USB        0x18u
#define SHENG_FSA4480_SEL_SBU_REVERSE   0x60u
#define SHENG_FSA4480_SEL_USB           0x18u

// PS5169 retimer on i2c0 (0x00a80000, reset TLMM GPIO 7 active-low)
#define SHENG_PS5169_I2C_ADDR           0x28u
#define SHENG_PS5169_REG_MODE           0x40u
#define SHENG_PS5169_REG_DP_CFG0        0xa0u
#define SHENG_PS5169_REG_DP_CFG1        0xa1u
#define SHENG_PS5169_REG_CHIP_ID        0xacu
#define SHENG_PS5169_CHIP_ID            0x6987u

enum ShengPs5169Mode {
    SHENG_PS5169_SAFE    = 0,
    SHENG_PS5169_USB     = 1,
    SHENG_PS5169_DP4     = 2,
    SHENG_PS5169_USB_DP2 = 3
};

// ---- SM8550 QMP v6 Combo PHY (0x088e8000, size 0x3000, qmp_combo_offsets_v3) ----
#define SHENG_QMP_PHY_BASE              UINT64_C(0x088e8000)
#define SHENG_QMP_PHY_SIZE              UINT64_C(0x3000)
#define SHENG_QMP_COM_OFF               0x0000u
#define SHENG_QMP_DP_SERDES_OFF         0x2000u
#define SHENG_QMP_DP_TX0_OFF            0x2200u
#define SHENG_QMP_DP_TX1_OFF            0x2600u
#define SHENG_QMP_DP_PHY_OFF            0x2a00u

// QMP COM registers (relative to SHENG_QMP_COM_OFF)
#define SHENG_QMP_COM_PHY_MODE_CTRL     0x000u
#define SHENG_QMP_COM_SW_RESET          0x004u
#define SHENG_QMP_COM_POWER_DOWN_CTRL   0x008u
#define SHENG_QMP_COM_SWI_CTRL          0x00cu
#define SHENG_QMP_COM_TYPEC_CTRL        0x010u
#define SHENG_QMP_COM_RESET_OVRD_CTRL   0x01cu

// QMP DP SERDES / DP PHY registers
#define SHENG_QMP_SERDES_BIAS_CLKBUF    0x0dcu
#define SHENG_QMP_DP_PHY_CFG            0x010u
#define SHENG_QMP_DP_PHY_CFG1           0x014u
#define SHENG_QMP_DP_PHY_PD_CTL         0x01cu
#define SHENG_QMP_DP_PHY_AUX_CFG0       0x020u
#define SHENG_QMP_DP_PHY_AUX_CFG1       0x024u
#define SHENG_QMP_DP_PHY_AUX_CFG2       0x028u
#define SHENG_QMP_DP_PHY_AUX_CFG3       0x02cu
#define SHENG_QMP_DP_PHY_AUX_CFG4       0x030u
#define SHENG_QMP_DP_PHY_AUX_CFG5       0x034u
#define SHENG_QMP_DP_PHY_AUX_CFG6       0x038u
#define SHENG_QMP_DP_PHY_AUX_CFG7       0x03cu
#define SHENG_QMP_DP_PHY_AUX_CFG8       0x040u
#define SHENG_QMP_DP_PHY_AUX_CFG9       0x044u
#define SHENG_QMP_DP_PHY_AUX_INT_MASK   0x058u
#define SHENG_QMP_DP_PHY_AUX_INT_CLR    0x05cu
#define SHENG_QMP_DP_PHY_AUX_INT_STAT   0x0e0u
#define SHENG_QMP_DP_PHY_STATUS         0x0e4u

// ---- SM8550 GCC / DISPCC DPTX0 clocks (dispcc-sm8550.c) ----
#define SHENG_GCC_USB3_COM_AUX_PA       UINT64_C(0x00139000)
#define SHENG_GCC_USB3_COM_AUX_OFF      0x060u
#define SHENG_DISPCC_BASE               UINT64_C(0x0af00000)
#define SHENG_DISPCC_SIZE               UINT64_C(0x10000)
#define SHENG_DISPCC_DPTX0_LINK_CBCR    0x8040u
#define SHENG_DISPCC_DPTX0_ROUTER_CBCR  0x8044u
#define SHENG_DISPCC_DPTX0_INTF_CBCR    0x8048u
#define SHENG_DISPCC_DPTX0_CRYPTO_CBCR  0x804cu
#define SHENG_DISPCC_DPTX0_PIXEL0_CBCR  0x8050u
#define SHENG_DISPCC_DPTX0_AUX_CBCR     0x8058u
#define SHENG_DISPCC_DPTX0_LINK_RCG     0x8170u
#define SHENG_DISPCC_DPTX0_LINK_DIV     0x8188u
#define SHENG_DISPCC_DPTX0_PIXEL0_RCG   0x818cu
#define SHENG_DISPCC_DPTX0_AUX_RCG      0x81bcu
#define SHENG_DISPCC_MDSS_GDSC          0x9000u

// ---- SM8550 DisplayPort 1.4 Controller (mdss_dp0 @ 0x0ae90000, sm8550.dtsi) ----
#define SHENG_DP_MMIO_BASE              UINT64_C(0x0ae90000)
#define SHENG_DP_MMIO_SIZE              UINT64_C(0x2000)
#define SHENG_DP_AHB_OFF                0x0000u
#define SHENG_DP_AUX_OFF                0x0200u
#define SHENG_DP_LINK_OFF               0x0400u
#define SHENG_DP_P0_OFF                 0x1000u
#define SHENG_DP_P1_OFF                 0x1400u

// DP AHB offsets (relative to SHENG_DP_AHB_OFF)
#define SHENG_DP_HW_VERSION             0x000u
#define SHENG_DP_SW_RESET               0x010u
#define SHENG_DP_PHY_CTRL               0x014u
#define SHENG_DP_INTR_STATUS            0x020u
#define SHENG_DP_INTR_STATUS2           0x024u

// DP AUX offsets (relative to SHENG_DP_AUX_OFF)
#define SHENG_DP_HPD_CTRL               0x000u
#define SHENG_DP_HPD_INT_MASK           0x00cu
#define SHENG_DP_HPD_REFTIMER           0x018u
#define SHENG_DP_HPD_EVENT_TIME_0       0x01cu
#define SHENG_DP_HPD_EVENT_TIME_1       0x020u
#define SHENG_DP_AUX_CTRL               0x030u
#define SHENG_DP_AUX_DATA               0x034u
#define SHENG_DP_AUX_TRANS_CTRL         0x038u
#define SHENG_DP_AUX_TIMEOUT_CNT        0x03cu
#define SHENG_DP_AUX_LIMITS             0x040u

// DP INTR_STATUS bits (status = bit 3*k, ack = bit 3*k+1, mask = bit 3*k+2)
#define SHENG_DP_INTR_AUX_DONE          (1u << 3)
#define SHENG_DP_INTR_WRONG_ADDR        (1u << 6)
#define SHENG_DP_INTR_TIMEOUT           (1u << 9)
#define SHENG_DP_INTR_NACK_DEFER        (1u << 12)
#define SHENG_DP_INTR_WRONG_CNT         (1u << 15)
#define SHENG_DP_INTR_I2C_NACK          (1u << 18)
#define SHENG_DP_INTR_I2C_DEFER         (1u << 21)
#define SHENG_DP_INTR_AUX_ERR           (1u << 27)
#define SHENG_DP_INTR_AUX_ALL           (SHENG_DP_INTR_AUX_DONE | SHENG_DP_INTR_WRONG_ADDR | \
                                         SHENG_DP_INTR_TIMEOUT | SHENG_DP_INTR_NACK_DEFER | \
                                         SHENG_DP_INTR_WRONG_CNT | SHENG_DP_INTR_I2C_NACK | \
                                         SHENG_DP_INTR_I2C_DEFER | SHENG_DP_INTR_AUX_ERR)

// ---- Structures ----

enum ShengDpAltDecodeResult {
    SHENG_DP_ALT_IGNORED = 0,
    SHENG_DP_ALT_ACK     = 1,
    SHENG_DP_ALT_NOTIFY  = 2
};

struct ShengDpAltmodeEvent {
    uint16_t svid;
    uint16_t vid;
    uint8_t  port_idx;
    uint8_t  orientation; // 0=normal(CC1), 1=reverse(CC2), 2=none
    uint8_t  mux_ctrl;    // 0=NO_CONN, 1=USB3_ONLY, 2=DP4LN, 3=USB3_DP, 4=TUNNELING
    uint8_t  pin_assign;  // DPAM_HPD_* (0..6)
    uint8_t  hpd_state;   // 0 or 1
    uint8_t  hpd_irq;     // 0 or 1
    uint8_t  is_legacy;   // 1 if decoded from SC8180X_NOTIFY_IND (0x13)
};

struct ShengDpRegWrite {
    uint8_t reg;
    uint8_t val;
};

struct ShengDpFsaPlan {
    uint8_t need_pre_disable;
    uint8_t pre_enable;
    uint8_t sel;
    uint8_t enable;
    uint8_t need_post_delay;
};

struct ShengDpDpcdCaps {
    uint8_t  rev;
    uint8_t  bw_code;
    uint32_t max_link_rate_khz;
    uint8_t  max_lanes;
    uint8_t  enhanced_frame;
    uint8_t  tps3_supported;
    uint8_t  tps4_supported;
    uint8_t  downspread;
};

#define SHENG_DP_MAX_MODES 16u

struct ShengDpTiming {
    uint32_t pixel_clock_khz;
    uint16_t h_active;
    uint16_t h_blank;
    uint16_t h_front_porch;
    uint16_t h_sync_width;
    uint16_t v_active;
    uint16_t v_blank;
    uint16_t v_front_porch;
    uint16_t v_sync_width;
    uint16_t refresh_hz;
    uint8_t  h_sync_neg;
    uint8_t  v_sync_neg;
    uint8_t  preferred;
};

struct ShengDpEdidInfo {
    uint8_t  valid;
    char     mfg[4];
    uint16_t product_id;
    uint8_t  width_cm;
    uint8_t  height_cm;
    char     name[16];
    uint8_t  audio_supported;
    uint8_t  audio_max_ch;
    uint8_t  audio_lpcm_48k;
    uint8_t  mode_count;
    struct ShengDpTiming modes[SHENG_DP_MAX_MODES];
};

struct ShengDpStatusSnapshot {
    uint8_t  enabled;
    uint8_t  stage;          // 0=off, 1=idle, 2=altmode_rx, 3=mux_ready, 4=aux_ready, 5=edid_ready
    uint8_t  alt_valid;
    uint8_t  dp_active;
    uint8_t  four_lane;
    uint8_t  reverse;
    uint8_t  hpd_state;
    uint8_t  pin_assign;
    uint8_t  mux_ctrl;
    uint16_t svid;
    uint32_t alt_count;
    uint8_t  fsa_ok;
    uint8_t  fsa_id;
    uint8_t  ps5169_ok;
    uint16_t ps5169_id;
    uint32_t dp_hw_version;
    uint32_t usb_com_aux;
    uint32_t disp_gdsc;
    uint32_t disp_aux_cbcr;
    uint32_t aux_ok;
    uint32_t aux_err;
    uint32_t aux_last_stat;
    uint8_t  dpcd_ok;
    struct ShengDpDpcdCaps dpcd;
    uint8_t  sink_count;
    uint32_t edid_bytes;
    struct ShengDpEdidInfo edid;
};

// ---- Pure-C helpers ----

static inline uint16_t sheng_dp_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t sheng_dp_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void sheng_dp_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static inline uint32_t sheng_dp_altmode_encode_write_req(uint8_t out[SHENG_DP_ALTMODE_REQ_BYTES],
                                                         uint32_t cmd, uint32_t arg)
{
    sheng_dp_put32(out + 0u, SHENG_DP_ALTMODE_OWNER);
    sheng_dp_put32(out + 4u, SHENG_DP_ALTMODE_MSG_REQ_RESP);
    sheng_dp_put32(out + 8u, SHENG_DP_ALTMODE_OP_WRITE_REQ);
    sheng_dp_put32(out + 12u, cmd);
    sheng_dp_put32(out + 16u, arg);
    sheng_dp_put32(out + 20u, 0u);
    return SHENG_DP_ALTMODE_REQ_BYTES;
}

static inline uint32_t sheng_dp_altmode_encode_pan_en(uint8_t out[SHENG_DP_ALTMODE_REQ_BYTES])
{
    return sheng_dp_altmode_encode_write_req(out, SHENG_DP_ALTMODE_CMD_PAN_EN, 0u);
}

static inline uint32_t sheng_dp_altmode_encode_pan_ack(uint8_t out[SHENG_DP_ALTMODE_REQ_BYTES],
                                                       uint32_t port_idx)
{
    return sheng_dp_altmode_encode_write_req(out, SHENG_DP_ALTMODE_CMD_PAN_ACK, port_idx);
}

static inline int sheng_dp_altmode_decode(const uint8_t *data, uint32_t len,
                                          struct ShengDpAltmodeEvent *out)
{
    if (!data || !out || len < 12u) return SHENG_DP_ALT_IGNORED;
    if (sheng_dp_le32(data + 0u) != SHENG_DP_ALTMODE_OWNER) return SHENG_DP_ALT_IGNORED;

    const uint32_t opcode_word = sheng_dp_le32(data + 8u);
    const uint32_t op = opcode_word & 0xffu;
    const uint16_t hdr_svid = (uint16_t)(opcode_word >> 16);

    if (op == SHENG_DP_ALTMODE_OP_WRITE_REQ) {
        return SHENG_DP_ALT_ACK;
    }

    memset(out, 0, sizeof(*out));
    if (op == SHENG_DP_ALTMODE_OP_NOTIFY_IND) {
        // SM8550/SM8650 usbc_notify is 32 bytes; accept >= 21 bytes so header + port/ori/mux/vid/svid/dpByte are valid.
        if (len < 21u) return SHENG_DP_ALT_IGNORED;
        out->port_idx = data[12];
        out->orientation = (data[13] <= 1u) ? data[13] : SHENG_DP_ORI_NONE;
        out->mux_ctrl = data[14];
        out->vid = sheng_dp_le16(data + 16u);
        const uint16_t body_svid = sheng_dp_le16(data + 18u);
        out->svid = hdr_svid ? hdr_svid : body_svid;
        if (out->svid == SHENG_DP_SVID) {
            const uint8_t dp_byte = data[20];
            out->pin_assign = dp_byte & 0x3fu;
            out->hpd_state = (dp_byte >> 6) & 1u;
            out->hpd_irq = (dp_byte >> 7) & 1u;
        }
        return SHENG_DP_ALT_NOTIFY;
    }

    if (op == SHENG_DP_ALTMODE_OP_SC8180X_IND) {
        if (len < 16u) return SHENG_DP_ALT_IGNORED;
        const uint32_t n = sheng_dp_le32(data + 12u);
        out->port_idx = (uint8_t)(n & 0xffu);
        const uint8_t ori = (uint8_t)((n >> 8) & 0xffu);
        out->orientation = (ori <= 1u) ? ori : SHENG_DP_ORI_NONE;
        out->mux_ctrl = (uint8_t)((n >> 16) & 0xffu);
        out->pin_assign = (uint8_t)((n >> 24) & 0x3fu);
        out->hpd_state = (uint8_t)((n >> 30) & 1u);
        out->hpd_irq = (uint8_t)((n >> 31) & 1u);
        out->svid = hdr_svid ? hdr_svid : ((out->mux_ctrl == SHENG_DP_MUX_DP4LN ||
                                            out->mux_ctrl == SHENG_DP_MUX_USB3_DP) ? SHENG_DP_SVID : 0u);
        out->is_legacy = 1u;
        return SHENG_DP_ALT_NOTIFY;
    }

    return SHENG_DP_ALT_IGNORED;
}

static inline int sheng_dp_altmode_is_dp_active(const struct ShengDpAltmodeEvent *ev,
                                                int *out_four_lane, int *out_reverse)
{
    if (!ev) return 0;
    const int active = (ev->svid == SHENG_DP_SVID) &&
                       (ev->mux_ctrl == SHENG_DP_MUX_DP4LN || ev->mux_ctrl == SHENG_DP_MUX_USB3_DP);
    if (out_four_lane) {
        if (ev->mux_ctrl == SHENG_DP_MUX_DP4LN) *out_four_lane = 1;
        else if (ev->mux_ctrl == SHENG_DP_MUX_USB3_DP) *out_four_lane = 0;
        else *out_four_lane = (ev->pin_assign == SHENG_DP_PIN_C || ev->pin_assign == SHENG_DP_PIN_E) ? 1 : 0;
    }
    if (out_reverse) {
        *out_reverse = (ev->orientation == SHENG_DP_ORI_REVERSE) ? 1 : 0;
    }
    return active;
}

// Plans FSA4480 register writes matching mainline drivers/usb/typec/mux/fsa4480.c.
static inline void sheng_dp_plan_fsa4480(int dp_active, int reverse, uint8_t cur_enable,
                                         struct ShengDpFsaPlan *out)
{
    memset(out, 0, sizeof(*out));
    uint8_t enable = (uint8_t)(SHENG_FSA4480_ENABLE_DEVICE | SHENG_FSA4480_ENABLE_USB);
    uint8_t sel = SHENG_FSA4480_SEL_USB;

    if (dp_active) {
        enable |= SHENG_FSA4480_ENABLE_SBU;
        if (reverse) sel |= SHENG_FSA4480_SEL_SBU_REVERSE;
        out->need_post_delay = 1u;
    }
    if (cur_enable & SHENG_FSA4480_ENABLE_SBU) {
        out->need_pre_disable = 1u;
        out->pre_enable = (uint8_t)(cur_enable & (uint8_t)(~SHENG_FSA4480_ENABLE_SBU));
    }
    out->sel = sel;
    out->enable = enable;
}

// Plans PS5169 register writes matching drivers/usb/typec/mux/ps5169.c (ps5169_set).
static inline unsigned sheng_dp_plan_ps5169(enum ShengPs5169Mode mode, int reverse,
                                            struct ShengDpRegWrite out[3])
{
    if (!out) return 0u;
    switch (mode) {
    case SHENG_PS5169_SAFE:
        out[0].reg = SHENG_PS5169_REG_MODE;    out[0].val = 0x80u;
        out[1].reg = SHENG_PS5169_REG_DP_CFG0; out[1].val = 0x02u;
        out[2].reg = SHENG_PS5169_REG_DP_CFG1; out[2].val = 0x00u;
        return 3u;
    case SHENG_PS5169_USB:
        out[0].reg = SHENG_PS5169_REG_MODE;    out[0].val = reverse ? 0xd0u : 0xc0u;
        return 1u;
    case SHENG_PS5169_DP4:
        out[0].reg = SHENG_PS5169_REG_MODE;    out[0].val = reverse ? 0xb0u : 0xa0u;
        out[1].reg = SHENG_PS5169_REG_DP_CFG0; out[1].val = 0x00u;
        out[2].reg = SHENG_PS5169_REG_DP_CFG1; out[2].val = 0x04u;
        return 3u;
    case SHENG_PS5169_USB_DP2:
        out[0].reg = SHENG_PS5169_REG_MODE;    out[0].val = reverse ? 0xf0u : 0xe0u;
        out[1].reg = SHENG_PS5169_REG_DP_CFG0; out[1].val = 0x00u;
        out[2].reg = SHENG_PS5169_REG_DP_CFG1; out[2].val = 0x04u;
        return 3u;
    }
    return 0u;
}

static inline uint32_t sheng_dp_bw_code_to_khz(uint8_t code)
{
    if (code >= 0x1eu) return 810000u;
    if (code >= 0x14u) return 540000u;
    if (code >= 0x0au) return 270000u;
    if (code >= 0x06u) return 162000u;
    return 0u;
}

static inline int sheng_dp_dpcd_parse(const uint8_t dpcd[16], struct ShengDpDpcdCaps *out)
{
    if (!dpcd || !out) return 0;
    memset(out, 0, sizeof(*out));
    const uint32_t rate = sheng_dp_bw_code_to_khz(dpcd[1]);
    const uint8_t lanes = dpcd[2] & 0x1fu;
    if (!dpcd[0] || !rate || !lanes || lanes > 4u) return 0;
    out->rev = dpcd[0];
    out->bw_code = dpcd[1];
    out->max_link_rate_khz = rate;
    out->max_lanes = lanes;
    out->enhanced_frame = (dpcd[2] >> 7) & 1u;
    out->tps3_supported = (dpcd[2] >> 6) & 1u;
    out->tps4_supported = (dpcd[3] >> 7) & 1u;
    out->downspread = dpcd[3] & 1u;
    return 1;
}

static inline int sheng_dp_edid_checksum_ok(const uint8_t block[128])
{
    if (!block) return 0;
    uint8_t sum = 0u;
    for (unsigned i = 0; i < 128u; ++i) sum = (uint8_t)(sum + block[i]);
    return sum == 0u;
}

static inline void sheng_dp_edid_add_mode(struct ShengDpEdidInfo *info, const struct ShengDpTiming *m)
{
    if (!m->h_active || !m->v_active || !m->pixel_clock_khz) return;
    if (m->h_active > 4096u || m->v_active > 2160u) return;
    if (!m->h_blank || !m->v_blank) return;
    if ((uint32_t)m->h_front_porch + (uint32_t)m->h_sync_width > m->h_blank) return;
    if ((uint32_t)m->v_front_porch + (uint32_t)m->v_sync_width > m->v_blank) return;
    if (m->refresh_hz < 24u || m->refresh_hz > 165u) return;

    for (unsigned i = 0; i < info->mode_count; ++i) {
        if (info->modes[i].h_active == m->h_active &&
            info->modes[i].v_active == m->v_active &&
            info->modes[i].refresh_hz == m->refresh_hz) {
            if (m->preferred) info->modes[i].preferred = 1u;
            return;
        }
    }
    if (info->mode_count < SHENG_DP_MAX_MODES) {
        info->modes[info->mode_count++] = *m;
    }
}

static inline void sheng_dp_edid_parse_dtd(struct ShengDpEdidInfo *info, const uint8_t d[18], int preferred)
{
    const uint32_t pclk10k = (uint32_t)d[0] | ((uint32_t)d[1] << 8);
    if (!pclk10k) return;
    if (d[17] & 0x80u) return; // skip interlaced

    struct ShengDpTiming m;
    memset(&m, 0, sizeof(m));
    m.pixel_clock_khz = pclk10k * 10u;
    m.h_active        = (uint16_t)(d[2] | ((d[4] & 0xf0u) << 4));
    m.h_blank         = (uint16_t)(d[3] | ((d[4] & 0x0fu) << 8));
    m.v_active        = (uint16_t)(d[5] | ((d[7] & 0xf0u) << 4));
    m.v_blank         = (uint16_t)(d[6] | ((d[7] & 0x0fu) << 8));
    m.h_front_porch   = (uint16_t)(d[8] | ((d[11] & 0xc0u) << 2));
    m.h_sync_width    = (uint16_t)(d[9] | ((d[11] & 0x30u) << 4));
    m.v_front_porch   = (uint16_t)((d[10] >> 4) | ((d[11] & 0x0cu) << 2));
    m.v_sync_width    = (uint16_t)((d[10] & 0x0fu) | ((d[11] & 0x03u) << 4));
    if ((d[17] & 0x18u) == 0x18u) {
        m.h_sync_neg = (d[17] & 0x02u) ? 0u : 1u;
        m.v_sync_neg = (d[17] & 0x04u) ? 0u : 1u;
    }
    const uint64_t h_tot = (uint64_t)m.h_active + m.h_blank;
    const uint64_t v_tot = (uint64_t)m.v_active + m.v_blank;
    if (!h_tot || !v_tot) return;
    const uint64_t denom = h_tot * v_tot;
    const uint64_t hz = ((uint64_t)m.pixel_clock_khz * 1000ULL + denom / 2ULL) / denom;
    if (hz > 0xffffu) return;
    m.refresh_hz = (uint16_t)hz;
    m.preferred = preferred ? 1u : 0u;
    sheng_dp_edid_add_mode(info, &m);
}

static inline int sheng_dp_edid_parse(const uint8_t *edid, uint32_t len, struct ShengDpEdidInfo *out)
{
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!edid || len < 128u) return 0;

    static const uint8_t kMagic[8] = {0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00};
    if (memcmp(edid, kMagic, sizeof(kMagic)) != 0) return 0;
    if (!sheng_dp_edid_checksum_ok(edid)) return 0;

    out->valid = 1u;
    const uint16_t mfg = (uint16_t)(((uint16_t)edid[8] << 8) | edid[9]);
    for (unsigned i = 0; i < 3u; ++i) {
        const uint8_t ch = (uint8_t)((mfg >> (10u - 5u * i)) & 0x1fu);
        out->mfg[i] = (ch >= 1u && ch <= 26u) ? (char)('@' + ch) : '?';
    }
    out->mfg[3] = '\0';
    out->product_id = sheng_dp_le16(edid + 10u);
    out->width_cm = edid[21];
    out->height_cm = edid[22];

    for (unsigned i = 0; i < 4u; ++i) {
        const uint8_t *d = edid + 54u + i * 18u;
        if (d[0] == 0u && d[1] == 0u && d[2] == 0u && d[3] == 0xfcu) {
            unsigned p = 0u;
            for (unsigned j = 5u; j < 18u && p + 1u < sizeof(out->name); ++j) {
                const uint8_t b = d[j];
                if (b == 0x0au || b == 0x0du || b == 0x00u) break;
                out->name[p++] = (b >= 0x20u && b <= 0x7eu) ? (char)b : '?';
            }
            while (p > 0u && out->name[p - 1u] == ' ') --p;
            out->name[p] = '\0';
        } else if (d[0] != 0u || d[1] != 0u) {
            sheng_dp_edid_parse_dtd(out, d, i == 0u);
        }
    }

    for (uint32_t blk = 1u; (blk + 1u) * 128u <= len; ++blk) {
        const uint8_t *x = edid + blk * 128u;
        if (!sheng_dp_edid_checksum_ok(x)) continue;
        if (x[0] == 0x02u && x[2] >= 4u && x[2] <= 127u) {
            if (x[3] & 0x40u) {
                out->audio_supported = 1u;
                if (out->audio_max_ch < 2u) out->audio_max_ch = 2u;
                out->audio_lpcm_48k = 1u;
            }
            unsigned pos = 4u;
            const unsigned dtd_off = x[2];
            while (pos < dtd_off) {
                const uint8_t hdr = x[pos++];
                const uint8_t tag = (hdr >> 5) & 0x07u;
                const uint8_t blen = hdr & 0x1fu;
                if (pos + blen > dtd_off) break;
                if (tag == 1u) {
                    for (unsigned s = 0u; s + 3u <= blen; s += 3u) {
                        const uint8_t b0 = x[pos + s];
                        const uint8_t b1 = x[pos + s + 1u];
                        const uint8_t fmt = (b0 >> 3) & 0x0fu;
                        const uint8_t ch = (uint8_t)((b0 & 0x07u) + 1u);
                        if (fmt == 1u) {
                            out->audio_supported = 1u;
                            if (ch > out->audio_max_ch) out->audio_max_ch = ch;
                            if (b1 & 0x04u) out->audio_lpcm_48k = 1u;
                        }
                    }
                }
                pos += blen;
            }
            for (unsigned off = dtd_off; off + 18u <= 127u; off += 18u) {
                if (x[off] == 0u && x[off + 1u] == 0u) break;
                sheng_dp_edid_parse_dtd(out, x + off, 0);
            }
        }
    }

    if (out->mode_count == 0u) {
        struct ShengDpTiming fhd;
        memset(&fhd, 0, sizeof(fhd));
        fhd.pixel_clock_khz = 148500u;
        fhd.h_active = 1920u; fhd.h_blank = 280u; fhd.h_front_porch = 88u; fhd.h_sync_width = 44u;
        fhd.v_active = 1080u; fhd.v_blank = 45u;  fhd.v_front_porch = 4u;  fhd.v_sync_width = 5u;
        fhd.refresh_hz = 60u; fhd.preferred = 1u;
        sheng_dp_edid_add_mode(out, &fhd);
    }
    return 1;
}

static inline size_t sheng_dp_format_status(char *out, size_t cap,
                                            const struct ShengDpStatusSnapshot *s)
{
    if (!out || cap == 0u || !s) return 0u;
    size_t pos = 0u;
    int n = snprintf(out + pos, cap - pos,
                     "dp en=%u stage=%u alt=%u(%u) active=%u lanes=%u rev=%u hpd=%u pin=%u mux=%u svid=%#x\n",
                     s->enabled, s->stage, s->alt_valid, s->alt_count, s->dp_active,
                     s->dp_active ? (s->four_lane ? 4u : 2u) : 0u,
                     s->reverse, s->hpd_state, s->pin_assign, s->mux_ctrl, s->svid);
    if (n < 0) { out[0] = '\0'; return 0u; }
    pos = ((size_t)n < cap - pos) ? pos + (size_t)n : cap - 1u;

    if (pos + 1u < cap) {
        n = snprintf(out + pos, cap - pos,
                     "hw fsa=%u(%#x) ps5169=%u(%#x) dpver=%#x com_aux=%#x gdsc=%#x aux_cbcr=%#x\n",
                     s->fsa_ok, s->fsa_id, s->ps5169_ok, s->ps5169_id,
                     s->dp_hw_version, s->usb_com_aux, s->disp_gdsc, s->disp_aux_cbcr);
        if (n > 0) pos = ((size_t)n < cap - pos) ? pos + (size_t)n : cap - 1u;
    }

    if (pos + 1u < cap) {
        n = snprintf(out + pos, cap - pos,
                     "aux ok=%u err=%u stat=%#x dpcd=%u(rev=%#x rate=%u lanes=%u ef=%u tps3=%u tps4=%u) sink=%u\n",
                     s->aux_ok, s->aux_err, s->aux_last_stat, s->dpcd_ok,
                     s->dpcd.rev, s->dpcd.max_link_rate_khz, s->dpcd.max_lanes,
                     s->dpcd.enhanced_frame, s->dpcd.tps3_supported, s->dpcd.tps4_supported,
                     s->sink_count);
        if (n > 0) pos = ((size_t)n < cap - pos) ? pos + (size_t)n : cap - 1u;
    }

    if (pos + 1u < cap) {
        n = snprintf(out + pos, cap - pos,
                     "edid ok=%u bytes=%u mfg=%s prod=%#x size=%ux%ucm name=\"%s\" audio=%u(%uch) modes=%u\n",
                     s->edid.valid, s->edid_bytes,
                     s->edid.mfg[0] ? s->edid.mfg : "-",
                     s->edid.product_id, s->edid.width_cm, s->edid.height_cm,
                     s->edid.name, s->edid.audio_supported, s->edid.audio_max_ch,
                     s->edid.mode_count);
        if (n > 0) pos = ((size_t)n < cap - pos) ? pos + (size_t)n : cap - 1u;
    }

    for (unsigned i = 0; i < s->edid.mode_count && pos + 1u < cap; ++i) {
        const struct ShengDpTiming *m = &s->edid.modes[i];
        n = snprintf(out + pos, cap - pos,
                     "mode[%u] %ux%u@%u pclk=%u hb=%u hfp=%u hsw=%u vb=%u vfp=%u vsw=%u pol=%u%u%s\n",
                     i, m->h_active, m->v_active, m->refresh_hz, m->pixel_clock_khz,
                     m->h_blank, m->h_front_porch, m->h_sync_width,
                     m->v_blank, m->v_front_porch, m->v_sync_width,
                     m->h_sync_neg, m->v_sync_neg, m->preferred ? " pref" : "");
        if (n > 0) pos = ((size_t)n < cap - pos) ? pos + (size_t)n : cap - 1u;
    }
    return pos;
}

#ifdef __cplusplus
}
#endif

#endif // SHENG_DP_CORE_H
