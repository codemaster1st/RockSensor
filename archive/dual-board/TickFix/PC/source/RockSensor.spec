# -*- mode: python ; coding: utf-8 -*-
from pathlib import Path
import sys

bad_icu_dlls = {'icu.dll', 'icuin.dll', 'icuuc.dll', 'icudt58.dll'}
ffi_dll = Path(sys.prefix) / 'Library' / 'bin' / 'ffi.dll'
extra_binaries = [(str(ffi_dll), '.')] if ffi_dll.is_file() else []


a = Analysis(
    ['main.py'],
    pathex=[],
    binaries=extra_binaries,
    datas=[],
    hiddenimports=[],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=[],
    noarchive=False,
    optimize=0,
)
a.binaries = [
    binary
    for binary in a.binaries
    if Path(binary[0]).name.lower() not in bad_icu_dlls
]
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    [],
    exclude_binaries=True,
    name='RockSensor_Dual',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    console=False,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
)
coll = COLLECT(
    exe,
    a.binaries,
    a.datas,
    strip=False,
    upx=True,
    upx_exclude=[],
    name='RockSensor_Dual',
)
