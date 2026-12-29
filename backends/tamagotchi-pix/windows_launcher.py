# SPDX-License-Identifier: GPL-3.0-or-later
"""Windows launcher with a firmware picker and per-user save location."""

import os
import sys
from pathlib import Path

from boot_probe import main


def choose_firmware():
    import tkinter as tk
    from tkinter import filedialog

    root = tk.Tk()
    root.withdraw()
    try:
        return filedialog.askopenfilename(
            parent=root, title="Tamagotchi-Pix-Firmware auswählen",
            filetypes=[("Pix-Firmware", "*.zip *.u5 *.bin"), ("Alle Dateien", "*")],
        )
    finally:
        root.destroy()


def launch(args):
    if not args:
        firmware = choose_firmware()
        if not firmware:
            return 0
        args = [firmware]
    if len(args) == 1 and not args[0].startswith("-"):
        local_data = Path(os.environ.get("LOCALAPPDATA") or Path.home() / "AppData" / "Local")
        save_path = local_data / "PocketTama" / "Pix" / "pix.tamasave"
        args = [args[0], "--window", "--save-flash", str(save_path)]
    return main(args)


if __name__ == "__main__":
    sys.exit(launch(sys.argv[1:]))
