// SPDX-License-Identifier: BSD-2-Clause-Patent
// Track 1 Stage 1B (opt-in boot-arg disp-standby=1): read-only hardware register audit of
// SM8550 DISP_CC (0xaf00000), DPU 9.2 MDP INTF_1/2 (0xae01000), and Dual-DSI 6G v2.7
// (0xae94000 / 0xae96000) exported via kern.unixnu_disp_diag.
// State is heap-allocated only when disp-standby != 0 to keep kernel __DATA.__bss compact.
// Performs ZERO writes to any display control or clock register in Stage 1B.
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include "ShengDisplayStandby.h"

namespace {
struct Region {
    IOMemoryMap *map;
    uintptr_t va;
};

struct StandbyState {
    Region dispCc;
    Region mdp;
    Region dsi[2];
    IOLock *lock;
    sheng_disp_standby_audit audit;
    sheng_disp_standby_audit cachedRow;
    bool active;
};

StandbyState *volatile gState;

bool mapRegion(Region &r, uint64_t base, uint64_t size) {
    IODeviceMemory *mem = IODeviceMemory::withRange(base, size);
    r.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (mem) mem->release();
    r.va = r.map ? static_cast<uintptr_t>(r.map->getVirtualAddress()) : 0;
    return r.va != 0;
}

uint32_t rd32(uintptr_t base, uint32_t off) {
    return *reinterpret_cast<volatile uint32_t *>(base + off);
}

void sampleAuditLocked(StandbyState *st) {
    if (!st || !st->dispCc.va) return;
    sheng_disp_standby_audit &a = st->audit;
    const uintptr_t cc = st->dispCc.va;
    a.mdss_gdsc = rd32(cc, SHENG_DISP_CC_MDSS_GDSC);
    a.ahb = rd32(cc, SHENG_DISP_CC_AHB_CBCR);
    a.non_gdsc_ahb = rd32(cc, SHENG_DISP_CC_NON_GDSC_AHB_CBCR);
    a.rscc_ahb = rd32(cc, SHENG_DISP_CC_RSCC_AHB_CBCR);
    a.mdp = rd32(cc, SHENG_DISP_CC_MDP_CBCR);
    a.mdp_lut = rd32(cc, SHENG_DISP_CC_MDP_LUT_CBCR);
    a.vsync = rd32(cc, SHENG_DISP_CC_VSYNC_CBCR);
    a.pclk[0] = rd32(cc, SHENG_DISP_CC_PCLK0_CBCR);
    a.pclk[1] = rd32(cc, SHENG_DISP_CC_PCLK1_CBCR);
    a.byte_clk[0] = rd32(cc, SHENG_DISP_CC_BYTE0_CBCR);
    a.byte_clk[1] = rd32(cc, SHENG_DISP_CC_BYTE1_CBCR);
    a.byte_intf[0] = rd32(cc, SHENG_DISP_CC_BYTE0_INTF_CBCR);
    a.byte_intf[1] = rd32(cc, SHENG_DISP_CC_BYTE1_INTF_CBCR);
    a.esc[0] = rd32(cc, SHENG_DISP_CC_ESC0_CBCR);
    a.esc[1] = rd32(cc, SHENG_DISP_CC_ESC1_CBCR);

    const bool ready = sheng_disp_mmio_clocks_ready(a.mdss_gdsc, a.ahb) != 0;
    a.mmio_ready = ready ? 1u : 0u;
    if (ready && st->mdp.va) {
        const uintptr_t mdp = st->mdp.va;
        a.mdp_version = rd32(mdp, 0u);
        const uint32_t intfOff[2] = {SHENG_DISP_INTF1_OFF, SHENG_DISP_INTF2_OFF};
        for (unsigned i = 0; i < 2; ++i) {
            const uint32_t b = intfOff[i];
            a.intf_timing_en[i] = rd32(mdp, b + SHENG_DISP_INTF_TIMING_EN);
            a.intf_status[i] = rd32(mdp, b + SHENG_DISP_INTF_STATUS);
            a.intf_frame_count[i] = rd32(mdp, b + SHENG_DISP_INTF_FRAME_COUNT);
            a.intf_line_count[i] = rd32(mdp, b + SHENG_DISP_INTF_LINE_COUNT);
            a.intf_hsync[i] = rd32(mdp, b + SHENG_DISP_INTF_HSYNC_CTL);
            a.intf_vsync_period[i] = rd32(mdp, b + SHENG_DISP_INTF_VSYNC_PERIOD_F0);
        }
    }
    if (ready) {
        for (unsigned i = 0; i < 2; ++i) {
            if (!st->dsi[i].va) continue;
            sheng_disp_dsi_audit &d = a.dsi[i];
            const uintptr_t va = st->dsi[i].va;
            d.hw_version = rd32(va, SHENG_DSI_RAW_HW_VERSION);
            d.ctrl = rd32(va, sheng_dsi_reg_off(SHENG_DSI_XML_CTRL));
            d.status0 = rd32(va, sheng_dsi_reg_off(SHENG_DSI_XML_STATUS0));
            d.vid_cfg0 = rd32(va, sheng_dsi_reg_off(SHENG_DSI_XML_VID_CFG0));
            d.cmd_dma_ctrl = rd32(va, sheng_dsi_reg_off(SHENG_DSI_XML_CMD_DMA_CTRL));
            d.lane_status = rd32(va, sheng_dsi_reg_off(SHENG_DSI_XML_LANE_STATUS));
            d.lane_ctrl = rd32(va, sheng_dsi_reg_off(SHENG_DSI_XML_LANE_CTRL));
            d.clk_ctrl = rd32(va, sheng_dsi_reg_off(SHENG_DSI_XML_CLK_CTRL));
            d.clk_status = rd32(va, sheng_dsi_reg_off(SHENG_DSI_XML_CLK_STATUS));
            d.intr_ctrl = rd32(va, sheng_dsi_reg_off(SHENG_DSI_XML_INTR_CTRL));
        }
    }
    ++a.samples;
    a.stage = 2;
}
} // namespace

extern "C" void sheng_display_standby_probe(void) {
    if (__atomic_load_n(&gState, __ATOMIC_ACQUIRE) != nullptr) return;
    unsigned mode = 0;
    if (!PE_parse_boot_argn("disp-standby", &mode, sizeof mode) || mode == 0u) return;
    StandbyState *st = static_cast<StandbyState *>(IOMallocData(sizeof(StandbyState)));
    if (!st) return;
    bzero(st, sizeof(StandbyState));
    st->audit.requested_mode = mode;
    // Build 1 (Stage 1B): read-only audit only; never write display control registers.
    st->audit.active_mode = SHENG_DISP_MODE_AUDIT;
    st->lock = IOLockAlloc();
    if (!st->lock) {
        st->audit.stage = -1;
        __atomic_store_n(&gState, st, __ATOMIC_RELEASE);
        return;
    }
    if (!mapRegion(st->dispCc, SHENG_DISP_CC_BASE, SHENG_DISP_CC_SIZE)) {
        st->audit.stage = -2;
        __atomic_store_n(&gState, st, __ATOMIC_RELEASE);
        return;
    }
    if (!mapRegion(st->mdp, SHENG_DISP_MDP_BASE, SHENG_DISP_MDP_SIZE)) {
        st->audit.stage = -3;
        __atomic_store_n(&gState, st, __ATOMIC_RELEASE);
        return;
    }
    if (!mapRegion(st->dsi[0], SHENG_DISP_DSI0_BASE, SHENG_DISP_DSI_SIZE) ||
        !mapRegion(st->dsi[1], SHENG_DISP_DSI1_BASE, SHENG_DISP_DSI_SIZE)) {
        st->audit.stage = -4;
        __atomic_store_n(&gState, st, __ATOMIC_RELEASE);
        return;
    }
    st->audit.stage = 1;
    IOLockLock(st->lock);
    sampleAuditLocked(st);
    st->cachedRow = st->audit;
    st->active = true;
    IOLockUnlock(st->lock);
    __atomic_store_n(&gState, st, __ATOMIC_RELEASE);
}

extern "C" unsigned sheng_display_standby_diag_row(unsigned index, char *row, unsigned size) {
    if (!row || !size || index >= 4u) return 0u;
    StandbyState *st = __atomic_load_n(&gState, __ATOMIC_ACQUIRE);
    if (!st) return 0u;
    sheng_disp_standby_audit copy = {};
    if (st->lock) {
        IOLockLock(st->lock);
        if (index == 0u && st->active) {
            sampleAuditLocked(st);
            st->cachedRow = st->audit;
        }
        copy = st->active ? st->cachedRow : st->audit;
        IOLockUnlock(st->lock);
    } else {
        copy = st->audit;
    }
    return sheng_disp_standby_format_row(&copy, index, row, size);
}
