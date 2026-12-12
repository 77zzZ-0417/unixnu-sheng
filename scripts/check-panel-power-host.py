#!/usr/bin/env python3
"""Host tests of the panel's power across sleep (HANDOFF TODO-3.3): package/ShengPanelPower.h and package/ShengDscPps.h with
package/tests/panel_power_host.c."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = ROOT / 'kits/sheng' if (ROOT / 'kits/sheng').is_dir() else ROOT / 'package'

with tempfile.TemporaryDirectory() as tmp:
    for compiler, std in (('cc', '-std=c11'), ('c++', '-std=c++17')):
        exe = Path(tmp) / f'panel-power-host-{compiler}'
        source = PACKAGE / 'tests/panel_power_host.c'
        args = [compiler, std, '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-fsanitize=address,undefined']
        if compiler == 'c++':
            args += ['-x', 'c++']
        subprocess.run(args + [str(source), '-o', str(exe)], check=True)
        result = subprocess.run([str(exe)], capture_output=True, text=True)
        sys.stderr.write(result.stderr)
        if result.returncode != 0:
            raise SystemExit(f'FAIL: panel power host tests ({compiler})')
        print(f'{compiler}: {result.stdout.strip()}')
