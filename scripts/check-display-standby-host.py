#!/usr/bin/env python3
"""Host ASan/UBSan checks for ShengDisplayStandby.{h,cpp} and AppleARMBacklight BL_EN gating."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = ROOT / 'kits/sheng' if (ROOT / 'kits/sheng').is_dir() else ROOT / 'package'

with tempfile.TemporaryDirectory(prefix='display-standby-host-') as tmp:
    tmp_path = Path(tmp)
    for compiler, extra_flags, name in (
        ('cc', ['-std=c11'], 'display-standby-host-c'),
        ('c++', ['-x', 'c++', '-std=c++17'], 'display-standby-host-cxx'),
    ):
        exe = tmp_path / name
        build = subprocess.run(
            [compiler, *extra_flags, '-Wall', '-Wextra', '-Werror', '-O1', '-g',
             '-fsanitize=address,undefined', str(PACKAGE / 'tests/display_standby_host.c'),
             '-o', str(exe)],
            capture_output=True, text=True)
        if build.returncode != 0:
            sys.stderr.write(build.stderr)
            raise SystemExit(f'FAIL: display standby host tests ({compiler} build)')
        res = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stderr.write(res.stderr)
        if res.returncode != 0:
            raise SystemExit(f'FAIL: display standby host tests ({compiler} run)')
        print(f'{compiler}: {res.stdout.strip()}')

# Verify AppleARMBacklight.cpp Stage 1A KTZ8866 BL_EN bit-6 gating wiring and safety invariants.
bl_src = (PACKAGE / 'AppleARMBacklight.cpp').read_text()
for marker in ('ShengDisplayStandby.h', 'SHENG_KTZ8866_REG_BL_EN', 'SHENG_KTZ8866_BL_EN_BIT',
               'StepReadBlEn', 'StepWriteBlEnPre', 'StepWriteBlEnPost',
               'backlight-bl-en', 'sheng_ktz8866_bl_en_value', 'native_backlight_bl_en'):
    if marker not in bl_src:
        raise SystemExit(f'FAIL: AppleARMBacklight.cpp missing {marker!r}')
for forbidden in ('0x09', 'LCD_BIAS'):
    if forbidden in bl_src:
        raise SystemExit(f'FAIL: AppleARMBacklight.cpp must NOT touch LCD_BIAS ({forbidden!r})')

# Verify ShengDisplayStandby.cpp Stage 1B stays strictly read-only (zero MMIO writes).
standby_src = (PACKAGE / 'ShengDisplayStandby.cpp').read_text()
for marker in ('disp-standby', 'SHENG_DISP_MODE_AUDIT', 'sheng_disp_mmio_clocks_ready',
               'sheng_display_standby_probe', 'sheng_display_standby_diag_row'):
    if marker not in standby_src:
        raise SystemExit(f'FAIL: ShengDisplayStandby.cpp missing {marker!r}')
if 'wr32' in standby_src:
    raise SystemExit('FAIL: ShengDisplayStandby.cpp Stage 1B must stay strictly read-only (found wr32)')

# Verify BootDiagExport.c, LegacyDisplayProbe.cpp, and build-gop-legacy-display-27.py wiring.
export_src = (PACKAGE / 'BootDiagExport.c').read_text()
for marker in ('unixnu_panel_off_park', 'sheng_cpufreq_panel_off_park_control',
               'native_backlight_bl_en', 'sheng_display_standby_diag_row'):
    if marker not in export_src:
        raise SystemExit(f'FAIL: BootDiagExport.c missing {marker!r}')
if 'unixnu_panel_off_park, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED,' not in export_src:
    raise SystemExit('FAIL: kern.unixnu_panel_off_park must be root-only RW (no CTLFLAG_ANYBODY)')

probe_src = (PACKAGE / 'LegacyDisplayProbe.cpp').read_text()
if 'sheng_display_standby_probe' not in probe_src:
    raise SystemExit('FAIL: LegacyDisplayProbe.cpp missing sheng_display_standby_probe')

builder_src = (ROOT / 'scripts/build-gop-legacy-display-27.py').read_text()
for marker in ("'ShengDisplayStandby'", "'ShengDisplayStandby.cpp'", "'ShengDisplayStandby.h'"):
    if marker not in builder_src:
        raise SystemExit(f'FAIL: build-gop-legacy-display-27.py missing {marker}')

print('PASS: display standby and KTZ8866 BL_EN host tests')
