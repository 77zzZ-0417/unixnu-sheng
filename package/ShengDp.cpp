// SPDX-License-Identifier: BSD-2-Clause-Patent
// Xiaomi Pad 6S Pro (sheng / SM8550) USB-C DisplayPort Alt-Mode bring-up (Phase 1).
// Implements PMIC GLINK AltMode (owner 32780), FSA4480 SBU AUX switch (shared i2c_hub_2),
// PS5169 retimer / QMP v6 Combo DP PHY coordination, DISPCC DPTX0 AUX clocks, and
// polled SM8550 DPTX0 (0x0ae90000) AUX / DPCD / EDID discovery.
// Gated strictly behind boot argument dp=1; zero side effects when unset or 0.

#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

#include "ShengDp.h"
#include "ShengDpCore.h"

#ifdef __APPLE__
#define SHENG_DP_RO_CONST __attribute__((section("__DATA_CONST,__const")))
#else
#define SHENG_DP_RO_CONST
#endif

extern "C" {
int sheng_i2c_hub2_xfer(uint8_t addr, uint8_t reg, uint8_t *val, int is_write) __attribute__((weak_import));
int qcom_ps5169_set_mode(uint8_t mode, bool reverse, uint16_t *outId) __attribute__((weak_import));
int qcom_qmp_set_dp_mode(bool dpActive, bool fourLane, bool reverse) __attribute__((weak_import));
}

namespace {

struct RegPair {
    uint16_t off;
    uint8_t val;
};

// Linux drivers/phy/qualcomm/phy-qcom-qmp-combo.c: qmp_v4_dp_aux_init (sm8550_usb3dpphy_cfg).
static const RegPair kQmpV4AuxCfg[10] SHENG_DP_RO_CONST = {
    {SHENG_QMP_DP_PHY_AUX_CFG0, 0x00u},
    {SHENG_QMP_DP_PHY_AUX_CFG1, 0x13u},
    {SHENG_QMP_DP_PHY_AUX_CFG2, 0xa4u},
    {SHENG_QMP_DP_PHY_AUX_CFG3, 0x00u},
    {SHENG_QMP_DP_PHY_AUX_CFG4, 0x0au},
    {SHENG_QMP_DP_PHY_AUX_CFG5, 0x26u},
    {SHENG_QMP_DP_PHY_AUX_CFG6, 0x0au},
    {SHENG_QMP_DP_PHY_AUX_CFG7, 0x03u},
    {SHENG_QMP_DP_PHY_AUX_CFG8, 0xb7u},
    {SHENG_QMP_DP_PHY_AUX_CFG9, 0x03u},
};

static const uint8_t kAuxCfg1Cal[3] SHENG_DP_RO_CONST = {0x13u, 0x23u, 0x1du};

struct MmioWin {
    IOMemoryMap *map;
    uintptr_t va;
};

struct ShengDpState {
    IOLock *lock;
    MmioWin gcc39;
    MmioWin qmpPhy;
    MmioWin dispCc;
    MmioWin dpMmio;

    bool dirty;
    bool reprobeReq;
    bool diagProbeReq;
    bool teardownReq;
    bool auxClkOn;
    bool phyAuxReady;
    uint8_t auxCfgIdx;
    uint8_t fsaCurEnable;
    bool fsaProbed;
    int lastCtrl;

    ShengDpAltmodeEvent alt;
    ShengDpStatusSnapshot snap;
    uint8_t edidRaw[512];
};

// Keep static __DATA footprint minimal (12 bytes); ShengDpState lives in IOMallocData when dp=1.
static ShengDpState *volatile gDp = nullptr;
static volatile uint32_t gDpEnabled = 0u;

inline uint32_t rd32(uintptr_t base, uint32_t off) {
    return *reinterpret_cast<volatile uint32_t *>(base + off);
}

inline void wr32(uintptr_t base, uint32_t off, uint32_t v) {
    *reinterpret_cast<volatile uint32_t *>(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

bool waitMask(uintptr_t base, uint32_t off, uint32_t mask, uint32_t want, unsigned tries, unsigned delayUs) {
    for (unsigned i = 0; i < tries; ++i) {
        if ((rd32(base, off) & mask) == want) return true;
        IODelay(delayUs);
    }
    return (rd32(base, off) & mask) == want;
}

bool mapWin(MmioWin &w, uint64_t pa, uint64_t size) {
    if (w.va) return true;
    IODeviceMemory *mem = IODeviceMemory::withRange(pa, size);
    if (!mem) return false;
    w.map = mem->map(kIOMapAnywhere | kIOMapInhibitCache);
    mem->release();
    w.va = w.map ? static_cast<uintptr_t>(w.map->getVirtualAddress()) : 0u;
    return w.va != 0u;
}

bool dpBootArgEnabled() {
    unsigned v = 0u;
    return PE_parse_boot_argn("dp", &v, sizeof(v)) && v != 0u;
}

// ---- Board I2C: FSA4480 SBU AUX switch over shared i2c_hub_2 ----

bool fsaReadReg(uint8_t reg, uint8_t *out) {
    if (!&sheng_i2c_hub2_xfer || !out) return false;
    return sheng_i2c_hub2_xfer(SHENG_FSA4480_I2C_ADDR, reg, out, 0) == 0;
}

bool fsaWriteReg(uint8_t reg, uint8_t val) {
    if (!&sheng_i2c_hub2_xfer) return false;
    return sheng_i2c_hub2_xfer(SHENG_FSA4480_I2C_ADDR, reg, &val, 1) == 0;
}

bool fsaEnsureProbed(ShengDpState *st) {
    if (st->fsaProbed) return st->snap.fsa_ok != 0u;
    uint8_t id = 0u, en = 0u;
    const bool okId = fsaReadReg(SHENG_FSA4480_REG_DEVICE_ID, &id);
    const bool okEn = okId && fsaReadReg(SHENG_FSA4480_REG_SWITCH_ENABLE, &en);
    st->fsaProbed = okId;
    st->snap.fsa_ok = okId ? 1u : 0u;
    st->snap.fsa_id = id;
    if (okEn) st->fsaCurEnable = en;
    else st->fsaCurEnable = (uint8_t)(SHENG_FSA4480_ENABLE_DEVICE | SHENG_FSA4480_ENABLE_USB);
    return okId;
}

bool fsaConfigure(ShengDpState *st, bool dpActive, bool reverse) {
    if (!fsaEnsureProbed(st)) return false;
    ShengDpFsaPlan plan;
    sheng_dp_plan_fsa4480(dpActive ? 1 : 0, reverse ? 1 : 0, st->fsaCurEnable, &plan);
    if (plan.need_pre_disable) {
        if (!fsaWriteReg(SHENG_FSA4480_REG_SWITCH_ENABLE, plan.pre_enable)) return false;
        IODelay(40); // Linux fsa4480.c: 35 us settle before re-routing SBU
    }
    if (!fsaWriteReg(SHENG_FSA4480_REG_SWITCH_SELECT, plan.sel)) return false;
    if (!fsaWriteReg(SHENG_FSA4480_REG_SWITCH_ENABLE, plan.enable)) return false;
    if (plan.need_post_delay) IODelay(20); // Linux fsa4480.c: 15 us turn-on settle
    st->fsaCurEnable = plan.enable;
    return true;
}

// ---- SM8550 DISPCC DPTX0 AUX clock ----

bool dispccBranch(uintptr_t cc, uint32_t cbcrOff, bool enable) {
    uint32_t v = rd32(cc, cbcrOff);
    if (enable) {
        v |= 1u;
        wr32(cc, cbcrOff, v);
        return waitMask(cc, cbcrOff, 1u << 31, 0u, 2000, 5);
    }
    v &= ~1u;
    wr32(cc, cbcrOff, v);
    return true;
}

bool dispccUpdateRcg(uintptr_t cc, uint32_t cmdOff) {
    wr32(cc, cmdOff, rd32(cc, cmdOff) | 1u);
    return waitMask(cc, cmdOff, 1u, 0u, 2000, 5);
}

bool dispccEnableAuxClk(ShengDpState *st) {
    if (!mapWin(st->dispCc, SHENG_DISPCC_BASE, SHENG_DISPCC_SIZE)) return false;
    const uintptr_t cc = st->dispCc.va;
    // Internal DSI owns MDSS_GDSC; verify it is on (never turn it off).
    uint32_t gdsc = rd32(cc, SHENG_DISPCC_MDSS_GDSC);
    if (!(gdsc & (1u << 31))) {
        wr32(cc, SHENG_DISPCC_MDSS_GDSC, (gdsc & ~1u) | (1u << 11));
        waitMask(cc, SHENG_DISPCC_MDSS_GDSC, 1u << 31, 1u << 31, 2000, 50);
        gdsc = rd32(cc, SHENG_DISPCC_MDSS_GDSC);
    }
    st->snap.disp_gdsc = gdsc;
    if (!(gdsc & (1u << 31))) return false;
    // AUX RCG = BI_TCXO (src=0, div=0).
    wr32(cc, SHENG_DISPCC_DPTX0_AUX_RCG + 4u, 0u);
    dispccUpdateRcg(cc, SHENG_DISPCC_DPTX0_AUX_RCG);
    const bool ok = dispccBranch(cc, SHENG_DISPCC_DPTX0_AUX_CBCR, true);
    st->snap.disp_aux_cbcr = rd32(cc, SHENG_DISPCC_DPTX0_AUX_CBCR);
    st->auxClkOn = ok;
    return ok;
}

void dispccDisableAuxClk(ShengDpState *st) {
    if (!st->auxClkOn || !st->dispCc.va) return;
    dispccBranch(st->dispCc.va, SHENG_DISPCC_DPTX0_AUX_CBCR, false);
    st->snap.disp_aux_cbcr = rd32(st->dispCc.va, SHENG_DISPCC_DPTX0_AUX_CBCR);
    st->auxClkOn = false;
}

// ---- SM8550 QMP v6 Combo DP PHY (AUX phase) ----

bool phyAuxInit(ShengDpState *st, bool fourLane, bool reverse) {
    if (!mapWin(st->gcc39, SHENG_GCC_USB3_COM_AUX_PA, 0x1000u) ||
        !mapWin(st->qmpPhy, SHENG_QMP_PHY_BASE, SHENG_QMP_PHY_SIZE) ||
        !mapWin(st->dpMmio, SHENG_DP_MMIO_BASE, SHENG_DP_MMIO_SIZE)) {
        return false;
    }
    if (&qcom_qmp_set_dp_mode) {
        if (qcom_qmp_set_dp_mode(true, fourLane, reverse) != 0) return false;
    }
    // Verify GCC_USB3_PRIM_PHY_COM_AUX_CLK is unhalted BEFORE touching QMP PHY MMIO (NOC hang guard).
    st->snap.usb_com_aux = rd32(st->gcc39.va, SHENG_GCC_USB3_COM_AUX_OFF);
    if (st->snap.usb_com_aux & (1u << 31)) return false;

    const uintptr_t ahb = st->dpMmio.va + SHENG_DP_AHB_OFF;
    st->snap.dp_hw_version = rd32(ahb, SHENG_DP_HW_VERSION);

    // Pulse DP PHY soft reset in DPTX0 AHB controller.
    wr32(ahb, SHENG_DP_PHY_CTRL, 0x5u); // SW_RESET | SW_RESET_PLL
    IODelay(1000);
    wr32(ahb, SHENG_DP_PHY_CTRL, 0x0u);

    const uintptr_t serdes = st->qmpPhy.va + SHENG_QMP_DP_SERDES_OFF;
    const uintptr_t dpPhy  = st->qmpPhy.va + SHENG_QMP_DP_PHY_OFF;
    wr32(dpPhy, SHENG_QMP_DP_PHY_PD_CTL, 0x67u);
    wr32(serdes, SHENG_QMP_SERDES_BIAS_CLKBUF, 0x17u);
    for (unsigned i = 0; i < 10u; ++i) wr32(dpPhy, kQmpV4AuxCfg[i].off, kQmpV4AuxCfg[i].val);
    wr32(dpPhy, SHENG_QMP_DP_PHY_AUX_INT_MASK, 0x1fu);
    st->phyAuxReady = true;
    return true;
}

void phyCalibrateAux(ShengDpState *st) {
    if (!st->qmpPhy.va) return;
    st->auxCfgIdx = (st->auxCfgIdx + 1u) % 3u;
    wr32(st->qmpPhy.va + SHENG_QMP_DP_PHY_OFF, SHENG_QMP_DP_PHY_AUX_CFG1, kAuxCfg1Cal[st->auxCfgIdx]);
}

void phyAuxPowerOff(ShengDpState *st) {
    if (!st->qmpPhy.va || !st->phyAuxReady) return;
    const uintptr_t dpPhy = st->qmpPhy.va + SHENG_QMP_DP_PHY_OFF;
    wr32(dpPhy, SHENG_QMP_DP_PHY_CFG, 0x00u);
    IODelay(100);
    wr32(dpPhy, SHENG_QMP_DP_PHY_PD_CTL, 0x02u);
    st->phyAuxReady = false;
}

// ---- SM8550 DPTX0 Polled AUX Controller (IRQ masks stay 0 -> zero MDSS SPI 83 conflict) ----

void dpAuxClearPhyIrq(ShengDpState *st) {
    const uintptr_t dpPhy = st->qmpPhy.va + SHENG_QMP_DP_PHY_OFF;
    (void)rd32(dpPhy, SHENG_QMP_DP_PHY_AUX_INT_STAT);
    wr32(dpPhy, SHENG_QMP_DP_PHY_AUX_INT_CLR, 0x1fu);
    wr32(dpPhy, SHENG_QMP_DP_PHY_AUX_INT_CLR, 0x9fu);
    wr32(dpPhy, SHENG_QMP_DP_PHY_AUX_INT_CLR, 0x00u);
}

void dpAuxReset(ShengDpState *st) {
    const uintptr_t aux = st->dpMmio.va + SHENG_DP_AUX_OFF;
    const uint32_t ctrl = rd32(aux, SHENG_DP_AUX_CTRL);
    wr32(aux, SHENG_DP_AUX_CTRL, ctrl | 2u);
    IODelay(1000);
    wr32(aux, SHENG_DP_AUX_CTRL, ctrl & ~2u);
}

void dpAuxEnable(ShengDpState *st) {
    const uintptr_t ahb = st->dpMmio.va + SHENG_DP_AHB_OFF;
    const uintptr_t aux = st->dpMmio.va + SHENG_DP_AUX_OFF;
    // Keep ALL DPTX0 IRQ masks = 0 so MDSS SPI 83 never sees an unowned DP interrupt.
    wr32(ahb, SHENG_DP_INTR_STATUS, 0u);
    wr32(ahb, SHENG_DP_INTR_STATUS2, 0u);
    wr32(aux, SHENG_DP_HPD_INT_MASK, 0u);
    wr32(aux, SHENG_DP_HPD_REFTIMER, 0x00010013u);
    wr32(aux, SHENG_DP_HPD_EVENT_TIME_0, 0x03e800fau);
    wr32(aux, SHENG_DP_HPD_EVENT_TIME_1, 0x01f407d0u);
    wr32(aux, SHENG_DP_HPD_CTRL, 0x00000001u); // HPD_EN
    wr32(aux, SHENG_DP_AUX_TIMEOUT_CNT, 0xffffu);
    wr32(aux, SHENG_DP_AUX_LIMITS, 0xffffu);
    dpAuxReset(st);
    wr32(aux, SHENG_DP_AUX_CTRL, rd32(aux, SHENG_DP_AUX_CTRL) | 1u);
}

int dpAuxTransferOnce(ShengDpState *st, bool native, bool isRead, uint32_t addr,
                      uint8_t *buf, uint8_t size, bool noSendAddr, bool noSendStop) {
    if (!size || size > 16u || !buf) return -4;
    const uintptr_t ahb = st->dpMmio.va + SHENG_DP_AHB_OFF;
    const uintptr_t aux = st->dpMmio.va + SHENG_DP_AUX_OFF;

    const uint32_t stale = rd32(ahb, SHENG_DP_INTR_STATUS) & SHENG_DP_INTR_AUX_ALL;
    if (stale) wr32(ahb, SHENG_DP_INTR_STATUS, stale << 1);

    uint8_t hdr[4];
    hdr[0] = static_cast<uint8_t>(((addr >> 16) & 0x0fu) | (isRead ? 0x10u : 0x00u));
    hdr[1] = static_cast<uint8_t>((addr >> 8) & 0xffu);
    hdr[2] = static_cast<uint8_t>(addr & 0xffu);
    hdr[3] = static_cast<uint8_t>(size - 1u);

    const unsigned txLen = isRead ? 0u : static_cast<unsigned>(size);
    for (unsigned i = 0; i < txLen + 4u; ++i) {
        const uint8_t b = (i < 4u) ? hdr[i] : buf[i - 4u];
        uint32_t reg = (static_cast<uint32_t>(b) << 8) & 0x0000ff00u;
        if (i == 0u) reg |= 0x80000000u; // INDEX_WRITE = 0
        wr32(aux, SHENG_DP_AUX_DATA, reg);
    }

    wr32(aux, SHENG_DP_AUX_TRANS_CTRL, 0u);
    dpAuxClearPhyIrq(st);

    uint32_t tc = 0x200u; // GO
    if (!native) {
        tc |= 0x100u; // I2C
        if (noSendAddr) tc |= 0x400u;
        if (noSendStop) tc |= 0x800u;
    }
    wr32(aux, SHENG_DP_AUX_TRANS_CTRL, tc);

    uint32_t stat = 0u;
    for (unsigned i = 0; i < 2500u; ++i) {
        stat = rd32(ahb, SHENG_DP_INTR_STATUS) & SHENG_DP_INTR_AUX_ALL;
        if (stat) break;
        IODelay(20);
    }
    st->snap.aux_last_stat = stat;
    if (stat) wr32(ahb, SHENG_DP_INTR_STATUS, stat << 1);
    wr32(aux, SHENG_DP_AUX_TRANS_CTRL, rd32(aux, SHENG_DP_AUX_TRANS_CTRL) & ~0x200u);

    if (!stat || (stat & (SHENG_DP_INTR_TIMEOUT | SHENG_DP_INTR_AUX_ERR |
                          SHENG_DP_INTR_WRONG_ADDR | SHENG_DP_INTR_WRONG_CNT))) {
        ++st->snap.aux_err;
        dpAuxReset(st);
        return -3;
    }
    if (stat & (SHENG_DP_INTR_NACK_DEFER | SHENG_DP_INTR_I2C_DEFER)) return -2;
    if (stat & SHENG_DP_INTR_I2C_NACK) return -1;
    if (!(stat & SHENG_DP_INTR_AUX_DONE)) {
        ++st->snap.aux_err;
        return -3;
    }

    if (isRead) {
        wr32(aux, SHENG_DP_AUX_DATA, 0x80000000u | 1u); // INDEX_WRITE | READ
        (void)rd32(aux, SHENG_DP_AUX_DATA);             // dummy first word
        for (unsigned i = 0; i < size; ++i) {
            const uint32_t d = rd32(aux, SHENG_DP_AUX_DATA);
            buf[i] = static_cast<uint8_t>((d >> 8) & 0xffu);
        }
    }
    ++st->snap.aux_ok;
    return static_cast<int>(size);
}

bool dpcdRead(ShengDpState *st, uint32_t addr, uint8_t *buf, uint8_t size) {
    for (unsigned tries = 0; tries < 10u; ++tries) {
        const int rc = dpAuxTransferOnce(st, true, true, addr, buf, size, false, false);
        if (rc == static_cast<int>(size)) return true;
        if (rc == -3 && (tries == 3u || tries == 6u)) phyCalibrateAux(st);
        IODelay(rc == -2 ? 1000u : 2000u);
    }
    return false;
}

bool dpI2cWriteByte(ShengDpState *st, uint8_t i2cAddr, uint8_t val, bool noStop) {
    for (unsigned tries = 0; tries < 8u; ++tries) {
        uint8_t b = val;
        if (dpAuxTransferOnce(st, false, false, i2cAddr, &b, 1u, false, noStop) == 1) return true;
        IODelay(1500);
    }
    return false;
}

bool dpI2cReadChunk(ShengDpState *st, uint8_t i2cAddr, uint8_t *dst, uint8_t len) {
    for (unsigned tries = 0; tries < 10u; ++tries) {
        if (dpAuxTransferOnce(st, false, true, i2cAddr, dst, len, false, false) == static_cast<int>(len)) return true;
        IODelay(1500);
    }
    return false;
}

bool dpReadEdidBlock(ShengDpState *st, unsigned blk, uint8_t out[128]) {
    const uint8_t seg = static_cast<uint8_t>(blk / 2u);
    const uint8_t baseOff = static_cast<uint8_t>((blk & 1u) * 128u);
    for (unsigned off = 0; off < 128u; off += 16u) {
        if (seg > 0u) (void)dpI2cWriteByte(st, 0x30u, seg, true);
        if (!dpI2cWriteByte(st, 0x50u, static_cast<uint8_t>(baseOff + off), true)) return false;
        if (!dpI2cReadChunk(st, 0x50u, out + off, 16u)) return false;
    }
    return sheng_dp_edid_checksum_ok(out) != 0;
}

void clearSinkInfo(ShengDpState *st) {
    st->snap.dpcd_ok = 0u;
    memset(&st->snap.dpcd, 0, sizeof(st->snap.dpcd));
    st->snap.sink_count = 0u;
    st->snap.edid_bytes = 0u;
    memset(&st->snap.edid, 0, sizeof(st->snap.edid));
}

void teardownDp(ShengDpState *st, bool usbOnly, bool reverse) {
    phyAuxPowerOff(st);
    dispccDisableAuxClk(st);
    (void)fsaConfigure(st, false, reverse);
    if (&qcom_ps5169_set_mode) {
        uint16_t id = 0u;
        const int rc = qcom_ps5169_set_mode(usbOnly ? SHENG_PS5169_USB : SHENG_PS5169_SAFE, reverse, &id);
        st->snap.ps5169_ok = (rc == 0) ? 1u : 0u;
        if (id) st->snap.ps5169_id = id;
    }
    if (&qcom_qmp_set_dp_mode) (void)qcom_qmp_set_dp_mode(false, false, reverse);
    clearSinkInfo(st);
    st->snap.dp_active = 0u;
    st->snap.stage = 1u;
}

void probeHardwareReadOnly(ShengDpState *st) {
    (void)fsaEnsureProbed(st);
    if (mapWin(st->gcc39, SHENG_GCC_USB3_COM_AUX_PA, 0x1000u)) {
        st->snap.usb_com_aux = rd32(st->gcc39.va, SHENG_GCC_USB3_COM_AUX_OFF);
    }
    if (mapWin(st->dispCc, SHENG_DISPCC_BASE, SHENG_DISPCC_SIZE)) {
        st->snap.disp_gdsc = rd32(st->dispCc.va, SHENG_DISPCC_MDSS_GDSC);
        st->snap.disp_aux_cbcr = rd32(st->dispCc.va, SHENG_DISPCC_DPTX0_AUX_CBCR);
    }
    if (st->auxClkOn && mapWin(st->dpMmio, SHENG_DP_MMIO_BASE, SHENG_DP_MMIO_SIZE)) {
        st->snap.dp_hw_version = rd32(st->dpMmio.va + SHENG_DP_AHB_OFF, SHENG_DP_HW_VERSION);
    }
}

void runDpPhase1(ShengDpState *st, bool fourLane, bool reverse, bool hpdHigh, bool forceProbe) {
    const bool fsaOk = fsaConfigure(st, true, reverse);
    bool psOk = false;
    uint16_t psId = 0u;
    if (&qcom_ps5169_set_mode) {
        psOk = qcom_ps5169_set_mode(fourLane ? SHENG_PS5169_DP4 : SHENG_PS5169_USB_DP2, reverse, &psId) == 0;
        st->snap.ps5169_ok = psOk ? 1u : 0u;
        if (psId) st->snap.ps5169_id = psId;
    }
    if (!fsaOk || !psOk) {
        IOLog("sheng dp: mux setup failed fsa=%u(%x) ps5169=%u(%x)\n",
              fsaOk ? 1u : 0u, st->snap.fsa_id, psOk ? 1u : 0u, st->snap.ps5169_id);
        return;
    }
    st->snap.stage = 3u;

    if (!dispccEnableAuxClk(st) || !phyAuxInit(st, fourLane, reverse)) {
        IOLog("sheng dp: aux init failed gdsc=%x cbcr=%x com=%x\n",
              st->snap.disp_gdsc, st->snap.disp_aux_cbcr, st->snap.usb_com_aux);
        return;
    }
    dpAuxEnable(st);
    st->snap.stage = 4u;

    if (!hpdHigh && !forceProbe) {
        clearSinkInfo(st);
        return;
    }

    // Give sink/dongle AUX responder brief settle time after SBU/retimer switch.
    IOSleep(20);
    clearSinkInfo(st);

    uint8_t dpcd[16];
    memset(dpcd, 0, sizeof(dpcd));
    if (dpcdRead(st, 0x00000u, dpcd, sizeof(dpcd))) {
        st->snap.dpcd_ok = sheng_dp_dpcd_parse(dpcd, &st->snap.dpcd) ? 1u : 0u;
        uint8_t sc = 0u;
        if (dpcdRead(st, 0x00200u, &sc, 1u)) st->snap.sink_count = sc & 0x3fu;
    }

    memset(st->edidRaw, 0, sizeof(st->edidRaw));
    if (dpReadEdidBlock(st, 0u, st->edidRaw)) {
        uint32_t total = 128u;
        unsigned ext = st->edidRaw[126];
        if (ext > 3u) ext = 3u;
        for (unsigned b = 1u; b <= ext; ++b) {
            if (!dpReadEdidBlock(st, b, st->edidRaw + b * 128u)) break;
            total = (b + 1u) * 128u;
        }
        st->snap.edid_bytes = total;
        if (sheng_dp_edid_parse(st->edidRaw, total, &st->snap.edid)) {
            st->snap.stage = 5u;
        }
    }

    IOLog("sheng dp: phase1 lanes=%u rev=%u dpcd=%u(r%x/%u/%uln) edid=%u(%s %u modes)\n",
          fourLane ? 4u : 2u, reverse ? 1u : 0u, st->snap.dpcd_ok, st->snap.dpcd.rev,
          st->snap.dpcd.max_link_rate_khz, st->snap.dpcd.max_lanes,
          st->snap.edid.valid, st->snap.edid.name[0] ? st->snap.edid.name : st->snap.edid.mfg,
          st->snap.edid.mode_count);
}

void dpWorker(void *param, wait_result_t) {
    auto *st = static_cast<ShengDpState *>(param);
    thread_set_thread_name(current_thread(), "sheng-dp");
    st->snap.enabled = 1u;
    st->snap.stage = 1u;

    for (;;) {
        IOLockLock(st->lock);
        const bool dirty = st->dirty;
        const bool reprobe = st->reprobeReq;
        const bool diagReq = st->diagProbeReq;
        const bool tearReq = st->teardownReq;
        st->dirty = false;
        st->reprobeReq = false;
        st->diagProbeReq = false;
        st->teardownReq = false;
        const ShengDpAltmodeEvent ev = st->alt;
        IOLockUnlock(st->lock);

        if (diagReq) {
            IOLockLock(st->lock);
            probeHardwareReadOnly(st);
            IOLockUnlock(st->lock);
        }
        if (tearReq) {
            IOLockLock(st->lock);
            teardownDp(st, false, false);
            IOLockUnlock(st->lock);
        } else if (dirty || reprobe) {
            int fourLane = 0, reverse = 0;
            const bool active = sheng_dp_altmode_is_dp_active(&ev, &fourLane, &reverse) != 0;
            IOLockLock(st->lock);
            st->snap.dp_active = active ? 1u : 0u;
            st->snap.four_lane = fourLane ? 1u : 0u;
            st->snap.reverse = reverse ? 1u : 0u;
            if (active) {
                runDpPhase1(st, fourLane != 0, reverse != 0, ev.hpd_state != 0u, reprobe);
            } else if (st->phyAuxReady || st->auxClkOn || st->snap.stage > 2u) {
                teardownDp(st, ev.mux_ctrl == SHENG_DP_MUX_USB3_ONLY, reverse != 0);
            } else {
                st->snap.stage = st->snap.alt_valid ? 2u : 1u;
            }
            IOLockUnlock(st->lock);
        }
        IOSleep(100);
    }
}

} // namespace

extern "C" {

void sheng_dp_probe(void) {
    if (!dpBootArgEnabled()) return;
    if (__atomic_load_n(&gDp, __ATOMIC_ACQUIRE)) return;

    auto *st = static_cast<ShengDpState *>(IOMallocData(sizeof(ShengDpState)));
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->lock = IOLockAlloc();
    if (!st->lock) {
        IOFreeData(st, sizeof(ShengDpState));
        return;
    }
    st->snap.enabled = 1u;
    st->snap.stage = 1u;
    __atomic_store_n(&gDpEnabled, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&gDp, st, __ATOMIC_RELEASE);

    thread_t th = nullptr;
    if (kernel_thread_start(dpWorker, st, &th) == KERN_SUCCESS && th) {
        thread_deallocate(th);
    }
}

uint32_t sheng_dp_altmode_start(uint8_t *out) {
    if (!out || (!__atomic_load_n(&gDpEnabled, __ATOMIC_ACQUIRE) && !dpBootArgEnabled())) return 0u;
    return sheng_dp_altmode_encode_pan_en(out);
}

uint32_t sheng_dp_altmode_receive(const uint8_t *data, uint32_t length, uint8_t *out) {
    if (!__atomic_load_n(&gDpEnabled, __ATOMIC_ACQUIRE) && !dpBootArgEnabled()) return 0u;
    ShengDpAltmodeEvent ev;
    const int rc = sheng_dp_altmode_decode(data, length, &ev);
    if (rc != SHENG_DP_ALT_NOTIFY) return 0u;

    ShengDpState *st = __atomic_load_n(&gDp, __ATOMIC_ACQUIRE);
    if (st && st->lock) {
        IOLockLock(st->lock);
        st->alt = ev;
        st->snap.alt_valid = 1u;
        ++st->snap.alt_count;
        st->snap.svid = ev.svid;
        st->snap.mux_ctrl = ev.mux_ctrl;
        st->snap.pin_assign = ev.pin_assign;
        st->snap.hpd_state = ev.hpd_state;
        st->snap.reverse = (ev.orientation == SHENG_DP_ORI_REVERSE) ? 1u : 0u;
        if (st->snap.stage < 2u) st->snap.stage = 2u;
        st->dirty = true;
        IOLockUnlock(st->lock);
    }
    return out ? sheng_dp_altmode_encode_pan_ack(out, ev.port_idx) : 0u;
}

size_t sheng_dp_format_report(char *out, size_t capacity) {
    if (!out || capacity == 0u) return 0u;
    ShengDpState *st = __atomic_load_n(&gDp, __ATOMIC_ACQUIRE);
    ShengDpStatusSnapshot snap;
    memset(&snap, 0, sizeof(snap));
    if (st && st->lock) {
        IOLockLock(st->lock);
        snap = st->snap;
        IOLockUnlock(st->lock);
    }
    return sheng_dp_format_status(out, capacity, &snap);
}

int sheng_dp_control(int set, int value) {
    ShengDpState *st = __atomic_load_n(&gDp, __ATOMIC_ACQUIRE);
    if (!st || !st->lock) return -1;
    if (!set) return st->lastCtrl;
    if (value < 0 || value > 3) return -2;
    IOLockLock(st->lock);
    st->lastCtrl = value;
    if (value == 1) st->reprobeReq = true;
    else if (value == 2) st->diagProbeReq = true;
    else if (value == 3) st->teardownReq = true;
    IOLockUnlock(st->lock);
    return 0;
}

} // extern "C"
