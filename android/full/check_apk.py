# SPDX-License-Identifier: GPL-3.0-or-later
import io
import sys
import zipfile
from pathlib import Path

def audit(z):
    assert z.testzip() is None
    for path in z.namelist():
        if path == "DebugProbesKt.bin" and z.read(path).startswith(b"\xca\xfe\xba\xbe"):
            continue
        assert not path.lower().endswith((".bin",".u5",".tamasave",".rom",".flash",".rtc")), path

with zipfile.ZipFile(sys.argv[1]) as apk:
    audit(apk)
    libs = [Path(name).name for name in apk.namelist() if name.startswith("lib/arm64-v8a/")]
    for name in ("libpix.so","libPocketTama_arm64-v8a.so","libQt6Quick_arm64-v8a.so",
                 "libplugins_platforms_qtforandroid_arm64-v8a.so",
                 "libplugins_imageformats_qjpeg_arm64-v8a.so"):
        assert name in libs, name
    with zipfile.ZipFile(io.BytesIO(apk.read("assets/chaquopy/app.imy"))) as app:
        audit(app)
        for module in ("pix_worker", "qt_session", "boot_probe", "instruction_gate", "android_album"):
            assert any(n.startswith(module+".py") for n in app.namelist()), module
        assert b"android_album.decoder" in app.read("pix_worker.py")
        assert b"pix_album_decode\0" in apk.read("lib/arm64-v8a/libPocketTama_arm64-v8a.so")
        print(len(libs), "ARM64 libraries,",len(app.namelist()),"Python package entries")
