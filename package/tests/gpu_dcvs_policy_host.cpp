// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host unit tests for SM8550 GPU DCVS policy (package/GpuDcvsPolicy.h).
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include "../GpuDcvsPolicy.h"

namespace {
int gFails = 0;
#define CHECK(cond) do { \
    if (!(cond)) { \
        std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++gFails; \
    } \
} while (0)

ShengGpuDcvsInput baseInput(unsigned cur) {
    ShengGpuDcvsInput in = {};
    in.cur = cur;
    in.hold = 0;
    in.span_active = 1;
    in.active = true;
    in.busy_active = true;
    in.sum_busy = 1600000ull;   // 10% busy in 16 ms
    in.sum_ns = 16000000ull;
    in.need_mhz = 100ull;
    in.peak_mhz = 100ull;
    in.run_ns = 0;
    in.quiet_ns = 0;
    in.disp_age_ns = UINT64_MAX;
    in.touch_active = false;
    in.wake_active = false;
    in.gpu_mc = 65000;          // 65 C nominal
    return in;
}

void testConfigClamps() {
    auto c = sheng_gpu_dcvs_make_config(3, 6, 400, true, 90, 5);
    CHECK(c.floor == 3 && c.active_floor == 6 && c.idle_ns == 400000000ull);
    CHECK(c.max_mc == 90000 && c.hyst_mc == 5000 && c.display_wake);

    auto cLow = sheng_gpu_dcvs_make_config(0, 1, 10, false, 40, 1);
    CHECK(cLow.floor == 1 && cLow.active_floor == 1 && cLow.idle_ns == 80000000ull);
    CHECK(cLow.max_mc == 70000 && cLow.hyst_mc == 2000 && !cLow.display_wake);

    auto cHigh = sheng_gpu_dcvs_make_config(99, 99, 99999, true, 200, 99);
    CHECK(cHigh.floor == SHENG_GPU_TOP && cHigh.active_floor == SHENG_GPU_TOP && cHigh.idle_ns == 5000000000ull);
    CHECK(cHigh.max_mc == 105000 && cHigh.hyst_mc == 5000);
}

void testImmediateTopAndStepRamp() {
    const auto cfg = sheng_gpu_dcvs_make_config(3, 6, 400, true, 90, 5);
    ShengGpuDcvsState st = {};

    // 45% busy jumps immediately from L3 -> L8 (680 MHz)
    auto in = baseInput(3);
    in.sum_busy = 7200000ull; // 45%
    auto d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == SHENG_GPU_TOP && d.reason == 1 && !d.display_boosted);

    // 25% busy steps +2 from L3 -> L5
    in = baseInput(3);
    in.sum_busy = 4000000ull; // 25%
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 5 && d.reason == 2);

    // 25% busy from L7 caps at L8
    in = baseInput(7);
    in.sum_busy = 4000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == SHENG_GPU_TOP && d.reason == 2);
}

void testDisplayBoundBoostAndExpiry() {
    const auto cfg = sheng_gpu_dcvs_make_config(3, 6, 400, true, 90, 5);
    ShengGpuDcvsState st = {};

    // Display fence wait 50 ms ago + active GPU at 10% busy -> instant L8 with display_boosted
    auto in = baseInput(3);
    in.disp_age_ns = 50000000ull;
    auto d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == SHENG_GPU_TOP && d.reason == 1 && d.display_boosted);

    // Expired display wait (251 ms) does NOT boost to L8; raises to active_floor L6 instead
    in = baseInput(3);
    in.disp_age_ns = 251000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 6 && d.reason == 7 && !d.display_boosted);

    // Disabled display_wake ignores fresh display wait
    const auto cfgOff = sheng_gpu_dcvs_make_config(3, 6, 400, false, 90, 5);
    in = baseInput(3);
    in.disp_age_ns = 10000000ull;
    d = sheng_gpu_dcvs_decide(&cfgOff, &in, &st);
    CHECK(d.want == 6 && d.reason == 7 && !d.display_boosted);

    // Inactive GPU does NOT trigger display_bound even with fresh wait
    in = baseInput(3);
    in.active = false;
    in.busy_active = false;
    in.span_active = 0;
    in.sum_busy = 0;
    in.disp_age_ns = 5000000ull;
    in.quiet_ns = 100000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 3 && !d.display_boosted && !d.rested);
}

void testActiveFloorAndAntiSawtoothHysteresis() {
    const auto cfg = sheng_gpu_dcvs_make_config(3, 6, 400, true, 90, 5);
    ShengGpuDcvsState st = {};

    // Starting at L8 with light active load (10% busy): requires 8 + hold windows to step down L8->L7
    auto in = baseInput(8);
    in.hold = 1; // just stepped up -> needs 9 windows
    for (unsigned i = 0; i < 8; ++i) {
        auto d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
        CHECK(d.want == 8);
    }
    auto d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 7 && d.reason == 3);

    // Once at active_floor L6 while busy_active, never steps down below L6
    st = {};
    in = baseInput(6);
    for (unsigned i = 0; i < 20; ++i) {
        d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
        CHECK(d.want == 6);
    }

    // Brief 350 ms CPU stall (idle GPU) does NOT drop to L3; >= 400 ms drops cleanly and sets rested
    st = {};
    in = baseInput(8);
    in.span_active = 0;
    in.active = false;
    in.busy_active = false;
    in.sum_busy = 0;
    in.quiet_ns = 350000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 8 && !d.rested);

    in.quiet_ns = 400000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 3 && d.reason == 4 && d.rested);
}

void testThermalHeadroomAndCoolingHysteresis() {
    const auto cfg = sheng_gpu_dcvs_make_config(3, 6, 400, true, 95, 5); // 90..95 C band
    ShengGpuDcvsState st = {};
    auto in = baseInput(8);
    in.sum_busy = 14000000ull; // 87.5% busy -> wants L8

    // 88.8 C (steady-state gaming) and 90.0 C: full 680 MHz (L8), not warm_capped
    in.gpu_mc = 88800;
    auto d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 8 && !d.warm_capped && !d.cooling_sample && !st.cooling);
    in.gpu_mc = 90000;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 8 && !d.warm_capped && !d.cooling_sample && !st.cooling);

    // 90.6 C: rounded headroom keeps full 680 MHz (L8), no premature drop right above 90 C
    in.gpu_mc = 90600;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 8 && !d.warm_capped && !st.cooling);

    // Warm band eases across 4 steps down to warm_floor = L4 (401 MHz), avoiding steep mid-band drops
    const struct { int32_t mc; unsigned expect; } ladder[] = {
        {91000, 7}, {92000, 6}, {93200, 5}, {94600, 4},
    };
    for (const auto &pt : ladder) {
        in.gpu_mc = pt.mc;
        d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
        CHECK(d.want == pt.expect && d.warm_capped && !d.cooling_sample && !st.cooling);
    }
    // 95.0 C enters cooling latch -> floor L3
    in.gpu_mc = 95000;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 3 && d.cooling_sample && st.cooling);
    CHECK(!sheng_gpu_dcvs_eligible(&cfg, st.cooling, in.gpu_mc, 3));

    // Cooling latch holds at 91.0 C (above 90 C resume)
    in.gpu_mc = 91000;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 3 && d.cooling_sample && st.cooling);

    // Exits cooling cleanly at <= 90.0 C -> back to L8
    in.gpu_mc = 90000;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 8 && !d.cooling_sample && !d.warm_capped && !st.cooling);

    // THERMAL_NONE clears cooling safely without UB
    st.cooling = true;
    in.gpu_mc = SHENG_GPU_THERMAL_NONE;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 8 && !st.cooling && !d.cooling_sample && !d.warm_capped);
    CHECK(sheng_gpu_dcvs_eligible(&cfg, st.cooling, SHENG_GPU_THERMAL_NONE, 3));
    CHECK(!sheng_gpu_dcvs_eligible(&cfg, st.cooling, SHENG_GPU_THERMAL_NONE, 8));

    // Runtime effective config (thermal_floor=1): warm band still floors at L4, hard cooldown drops to L1
    auto cfgLowFloor = cfg;
    cfgLowFloor.thermal_floor = 1;
    st = {};
    in.gpu_mc = 94600;
    d = sheng_gpu_dcvs_decide(&cfgLowFloor, &in, &st);
    CHECK(d.want == 4 && d.warm_capped && !d.cooling_sample && !st.cooling);
    in.gpu_mc = 95000;
    d = sheng_gpu_dcvs_decide(&cfgLowFloor, &in, &st);
    CHECK(d.want == 1 && d.cooling_sample && st.cooling);
}

void testBrightSaveDesktopFloor() {
    const auto base = sheng_gpu_dcvs_make_config(3, 6, 400, true, 95, 5);
    auto cfg = sheng_gpu_dcvs_effective_config_ex(&base, SHENG_GPU_PM_AUTO, false, 0, false);
    CHECK(cfg.floor == 3 && cfg.active_floor == 6 && cfg.allow_boost);
    sheng_gpu_dcvs_apply_bright_save(&cfg, SHENG_GPU_PM_AUTO, false, false, true);
    CHECK(cfg.floor == 1 && cfg.thermal_floor == 1 && cfg.active_floor == 6 && cfg.allow_boost);

    // Active GPU render (gaming) preserves floor=3 intact.
    auto gameCfg = sheng_gpu_dcvs_effective_config_ex(&base, SHENG_GPU_PM_AUTO, false, 0, true);
    sheng_gpu_dcvs_apply_bright_save(&gameCfg, SHENG_GPU_PM_AUTO, false, true, true);
    CHECK(gameCfg.floor == 3 && gameCfg.active_floor == 6);

    // bright_save=false keeps legacy floor=3.
    auto offCfg = sheng_gpu_dcvs_effective_config_ex(&base, SHENG_GPU_PM_AUTO, false, 0, false);
    sheng_gpu_dcvs_apply_bright_save(&offCfg, SHENG_GPU_PM_AUTO, false, false, false);
    CHECK(offCfg.floor == 3);
}

void testDesktopComposeSizing() {
    // Wave B2 v2: while the sticky desktop-compositing state holds, a display-bound wait or a busy span sizes the clock from the work
    // (about 70% busy) instead of jumping to L8; a long uninterrupted run, touch, and the desktop state off keep the old behaviour.
    const auto cfg = sheng_gpu_dcvs_make_config(1, 6, 400, true, 95, 5);
    ShengGpuDcvsState st = {};
    // The Music spinner: 35% busy at L8 (680 MHz) = 238 MHz of work, need (50%-busy MHz) = 476, display-bound.
    auto in = baseInput(8);
    in.sum_busy = 5600000ull; in.sum_ns = 16000000ull; in.need_mhz = 476ull; in.peak_mhz = 476ull; in.disp_age_ns = 1000000ull;
    auto d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == SHENG_GPU_TOP);                       // without the desktop state: display-bound boost to the top
    in.desktop = true;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 3 && d.reason == 9 && !d.display_boosted);   // 238 / 0.7 = 340 MHz -> L3 (348)
    // Busy at the sized clock (68% at L3) holds there instead of jumping to the top.
    in.cur = 3; in.sum_busy = 10900000ull; in.need_mhz = 476ull; in.peak_mhz = 476ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 3);
    // More work raises the size: 500 MHz of work -> 714 -> top.
    in.need_mhz = 1000ull; in.peak_mhz = 1000ull; in.sum_busy = 16000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == SHENG_GPU_TOP);
    // A 50 ms uninterrupted run still goes to the top; so does touch.
    in.need_mhz = 200ull; in.peak_mhz = 200ull; in.sum_busy = 15500000ull; in.run_ns = 60000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == SHENG_GPU_TOP && d.reason == 1);
    in.run_ns = 0; in.touch_active = true;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == SHENG_GPU_TOP && d.reason == 5);
    // Never below the floor; light desktop work rests at the floor.
    in.touch_active = false; in.cur = 3; in.need_mhz = 40ull; in.peak_mhz = 40ull; in.sum_busy = 800000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want >= cfg.floor && d.want <= 3);
    // The thermal envelope still caps the sized level.
    ShengGpuDcvsState hot = {};
    in.cur = 6; in.need_mhz = 900ull; in.peak_mhz = 900ull; in.sum_busy = 9000000ull; in.gpu_mc = 96000;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &hot);
    CHECK(d.want == cfg.floor && hot.cooling);
}

void testWave1BHighRateAnimAndColdWake() {
    auto base = sheng_gpu_dcvs_make_config(3, 3, 400, true, 95, 5);
    sheng_gpu_dcvs_set_display_wake_mode(&base, SHENG_GPU_DISPLAY_WAKE_DESKTOP);
    auto cfg = sheng_gpu_dcvs_effective_config_ex(&base, SHENG_GPU_PM_AUTO, false, 0, false);
    sheng_gpu_dcvs_apply_bright_save(&cfg, SHENG_GPU_PM_AUTO, false, false, true);
    CHECK(cfg.floor == 1 && cfg.active_floor == 3 && cfg.allow_boost);

    // 1. highRateAnim instant boost (even when sticky desktop sizing is active):
    //    light 10% GPU load jumps L1 -> L6 (550 MHz), moderate 35% jumps to L7 (615 MHz).
    ShengGpuDcvsState st = {};
    auto in = baseInput(1);
    in.desktop = true;
    in.active_display_swaps = true;
    in.high_rate_anim = true;
    in.sum_busy = 1600000ull; // 10%
    auto d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 6 && d.anim_boosted && d.display_boosted && d.reason == 7);

    in.cur = 6;
    in.sum_busy = 5600000ull; // 35%
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 7 && d.anim_boosted && d.display_boosted);

    // 2. Display >= 8 ms wait (over8) & DPU fence_miss boost during activeDisplaySwaps / highRateAnim:
    //    1x over8 -> L7 (615 MHz), >=2x over8 -> L8 (680 MHz); 1x fence_miss -> L6, >=2x -> L7.
    st = {};
    in = baseInput(1);
    in.desktop = true;
    in.active_display_swaps = true;
    in.sum_over8 = 1u;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 7 && d.anim_boosted && d.display_boosted && d.reason == 1);

    in.sum_over8 = 2u;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == SHENG_GPU_TOP && d.anim_boosted && d.display_boosted && d.reason == 1);

    in = baseInput(1);
    in.desktop = true;
    in.active_display_swaps = true;
    in.high_rate_anim = true;
    in.sum_fence_miss = 2u;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 7 && d.anim_boosted && d.display_boosted && d.reason == 1);

    // 3. CP_RB_WPTR 50 us cold-wake jump (< 75 C from idle L1/L2):
    //    jumps immediately to L6 (550 MHz) even with 0 measured busy yet; blocked at >= 75 C or L3 loading screen.
    CHECK(sheng_gpu_dcvs_cold_wake_eligible(&cfg, false, 60000, 1));
    CHECK(sheng_gpu_dcvs_cold_wake_eligible(&cfg, false, 74999, 2));
    CHECK(!sheng_gpu_dcvs_cold_wake_eligible(&cfg, false, 75000, 1));
    CHECK(!sheng_gpu_dcvs_cold_wake_eligible(&cfg, false, 60000, 3));
    CHECK(!sheng_gpu_dcvs_cold_wake_eligible(&cfg, true, 60000, 1));

    st = {};
    in = baseInput(1);
    in.desktop = true;
    in.sum_busy = 0;
    in.peak_mhz = 0;
    in.need_mhz = 0;
    in.gpu_mc = 60000;
    in.submit_wake = true;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 6 && d.anim_boosted && d.reason == 6 && !d.rested);

    // >= 75 C cold-wake does not jump from idle L1 without highRateAnim/load.
    in.gpu_mc = 75000;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 1 && !d.anim_boosted);

    // L3 (348 MHz) low-rate loading screen does not jump to L6 on cold-wake.
    in = baseInput(3);
    in.gpu_mc = 60000;
    in.submit_wake = true;
    in.sum_busy = 1600000ull; // 10%
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 3 && !d.anim_boosted);

    // 4. Clean return to L1 (220 MHz) after animation or 1-frame cold-wake blink stops (zero static idle regression):
    //    - ui_anim_boost holds L6 while active display swaps continue.
    st = {};
    in = baseInput(6);
    in.span_active = 0;
    in.active = false;
    in.busy_active = false;
    in.sum_busy = 0;
    in.active_display_swaps = true;
    in.ui_anim_boost = true;
    in.quiet_ns = 300000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 6 && !d.rested);

    //    - Once animation stops, quiet_ns >= 400 ms rests cleanly to L1.
    in.active_display_swaps = false;
    in.ui_anim_boost = false;
    in.quiet_ns = 400000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 1 && d.rested && d.reason == 4 && !d.anim_boosted);

    //    - Isolated cold-wake cursor blink (cold_wake_only=true) returns cleanly to L1 in 200 ms.
    in = baseInput(6);
    in.span_active = 0;
    in.active = false;
    in.busy_active = false;
    in.sum_busy = 0;
    in.cold_wake_only = true;
    in.quiet_ns = 200000000ull;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 1 && d.rested && d.reason == 4);

    // 5. Power/thermal safety gates: LPM, PanelOff, and >= 95 C hard cooldown override all Wave 1B boosts;
    //    CPUSS thermal_level=1 (4-thread background CPU load with cool GPU) still allows highRateAnim boost!
    const auto lpm = sheng_gpu_dcvs_effective_config_ex(&base, SHENG_GPU_PM_LOW_POWER, false, 0, false);
    const auto poff = sheng_gpu_dcvs_effective_config_ex(&base, SHENG_GPU_PM_AUTO, true, 0, false);
    const auto cpuHot = sheng_gpu_dcvs_effective_config_ex(&base, SHENG_GPU_PM_AUTO, false, 1, false);
    const auto trap = sheng_gpu_dcvs_effective_config_ex(&base, SHENG_GPU_PM_AUTO, false, 3, false);
    CHECK(!sheng_gpu_dcvs_cold_wake_eligible(&lpm, false, 50000, 1));
    CHECK(!sheng_gpu_dcvs_cold_wake_eligible(&poff, false, 50000, 1));
    CHECK(!sheng_gpu_dcvs_cold_wake_eligible(&trap, false, 50000, 1));
    CHECK(sheng_gpu_dcvs_cold_wake_eligible(&cpuHot, false, 60000, 1));

    st = {};
    in = baseInput(1);
    in.active_display_swaps = true;
    in.high_rate_anim = true;
    in.sum_over8 = 2u;
    in.submit_wake = true;
    in.gpu_mc = 60000;
    d = sheng_gpu_dcvs_decide(&lpm, &in, &st);
    CHECK(d.want == 3 && !d.anim_boosted); // LPM active_floor=3, allow_boost=false
    d = sheng_gpu_dcvs_decide(&poff, &in, &st);
    CHECK(d.want == 1 && !d.anim_boosted); // PanelOff active_floor=1, allow_boost=false
    d = sheng_gpu_dcvs_decide(&cpuHot, &in, &st);
    CHECK(d.want == SHENG_GPU_TOP && d.anim_boosted); // Cool GPU under CPU load still boosts!

    // GPU die >= 95 C hard cooldown overrides all Wave 1B boosts to L1.
    st = {};
    in.gpu_mc = 95000;
    d = sheng_gpu_dcvs_decide(&cfg, &in, &st);
    CHECK(d.want == 1 && d.cooling_sample && st.cooling && !d.anim_boosted);

    // 6. Cold-wake non-storm gating: strictly disallowed at L3..L5 and >= 75 C even when display_wake is eligible.
    for (unsigned lvl = 3u; lvl <= 5u; ++lvl) {
        CHECK(!sheng_gpu_dcvs_cold_wake_eligible(&cfg, false, 55000, lvl));
    }
    CHECK(sheng_gpu_dcvs_eligible(&cfg, false, 80000, 1));
    CHECK(!sheng_gpu_dcvs_cold_wake_eligible(&cfg, false, 80000, 1));
    CHECK(!sheng_gpu_dcvs_cold_wake_eligible(&cfg, false, 75000, 2));

    // 7. Time-bucketed 64 ms anim window: rapid sub-16 ms early wakeups (50 us / 2 ms) must NOT flush sumLatches!
    ShengGpuAnimWindow w = {};
    uint32_t sl = 0, so = 0, sm = 0;
    // Steady 120 Hz animation: 2 latches per 16 ms across 3 buckets -> 6 latches in 48 ms.
    sheng_gpu_anim_window_step(&w, 16000000ull, 2u, 0u, 0u, &sl, &so, &sm);
    CHECK(sl == 2u);
    sheng_gpu_anim_window_step(&w, 16000000ull, 2u, 1u, 0u, &sl, &so, &sm);
    CHECK(sl == 4u && so == 1u);
    sheng_gpu_anim_window_step(&w, 16000000ull, 2u, 0u, 1u, &sl, &so, &sm);
    CHECK(sl == 6u && so == 1u && sm == 1u);
    // 6 rapid 2 ms early display-wait / 50 us wake ticks (total 12 ms < 16 ms) with 0 new latches:
    // must NOT rotate/flush any bucket; sum_latches stays 6 (>= 4 highRateAnim intact!).
    for (unsigned i = 0; i < 6u; ++i) {
        sheng_gpu_anim_window_step(&w, 2000000ull, 0u, 0u, 0u, &sl, &so, &sm);
        CHECK(sl == 6u && so == 1u && sm == 1u);
    }
    // Additional 50 us wake ticks still stay inside the same 16 ms bucket.
    for (unsigned i = 0; i < 10u; ++i) {
        sheng_gpu_anim_window_step(&w, 50000ull, 0u, 0u, 0u, &sl, &so, &sm);
        CHECK(sl == 6u && so == 1u && sm == 1u);
    }
    // Once animation stops and 4 x 16 ms = 64 ms elapses with 0 deltas, all sums decay cleanly to 0.
    for (unsigned i = 0; i < 4u; ++i) {
        sheng_gpu_anim_window_step(&w, 16000000ull, 0u, 0u, 0u, &sl, &so, &sm);
    }
    CHECK(sl == 0u && so == 0u && sm == 0u);
    // Long idle gap (>= 80 ms) resets stale history and retains only the new tick's delta.
    sheng_gpu_anim_window_step(&w, 16000000ull, 3u, 1u, 1u, &sl, &so, &sm);
    CHECK(sl == 3u && so == 1u && sm == 1u);
    sheng_gpu_anim_window_step(&w, 100000000ull, 1u, 0u, 0u, &sl, &so, &sm);
    CHECK(sl == 1u && so == 0u && sm == 0u);
}
} // namespace

int main() {
    testConfigClamps();
    testImmediateTopAndStepRamp();
    testDisplayBoundBoostAndExpiry();
    testActiveFloorAndAntiSawtoothHysteresis();
    testThermalHeadroomAndCoolingHysteresis();
    testBrightSaveDesktopFloor();
    testDesktopComposeSizing();
    testWave1BHighRateAnimAndColdWake();
    if (gFails) {
        std::fprintf(stderr, "gpu_dcvs_policy_host: %d failures\n", gFails);
        return 1;
    }
    std::printf("PASS: gpu_dcvs_policy_host (all scenarios)\n");
    return 0;
}
