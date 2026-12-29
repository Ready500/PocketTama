# SPDX-License-Identifier: GPL-3.0-or-later
"""Interactive preview of the Pix sprite layer."""

import sys
import threading
import time
from queue import SimpleQueue

from i2c import RTC_TICKS_PER_SECOND
from lcd import PANEL_HEIGHT, PANEL_WIDTH
from touch import TOUCH_MASK


BLANK_FRAME = bytes(PANEL_WIDTH * PANEL_HEIGHT * 3)
DISPLAY_POLL_MS = 8
WINDOWS_DISPLAY_POLL_MS = 4
FRAME_INTERVAL = 1 / 60
LATE_FRAME_TICKS = 32
ANIMATION_GAP_TICKS = 100
MINIMUM_PRESS_TICKS = (80, 80, 80, 150)
REALTIME_BATCH_TICKS = 8
SWIPE_STEP_TICKS = 80
# A short chord opens Status. Keep all three pads down continuously
# through the firmware's illness check, then release them together.
SWIPE_MASKS = ((4, 2, 1), (1, 2, 4), (7,) * 8)
SWIPE_MIN_DISTANCE = 36


class WindowSession:
    def __init__(self):
        self.closed = threading.Event()
        self.reset_timing_and_inputs()

    def release_inputs(self):
        self.synthetic_pads = 0
        self.touch_mask = 0
        self.presses = SimpleQueue()
        self.swipes = SimpleQueue()
        self.last_press_end = 0
        self.swipe = ()
        self.swipe_start = 0
        self.press_until = [0] * len(MINIMUM_PRESS_TICKS)

    def reset_timing_and_inputs(self):
        self.release_inputs()
        self.frame = None
        self.next_frame = 0.0
        self.last_changed_frame_tick = 0
        self.last_changed_frame_time = 0.0
        self.exit_code = None
        self.fault_saved = False
        self.emulated_ticks = 0
        self.realtime_start = None
        self.clock_ticks = 0

    def pace(self, tick):
        if self.realtime_start is None:
            self.realtime_start = time.monotonic() - (tick - 1) / RTC_TICKS_PER_SECOND
        if tick % REALTIME_BATCH_TICKS:
            return 0
        self.emulated_ticks = tick
        # Use an absolute deadline so late wakeups do not accumulate drift.
        now = time.monotonic()
        delay = self.realtime_start + tick / RTC_TICKS_PER_SECOND - now
        if delay > 0:
            self.closed.wait(delay)
        return self.take_clock_ticks()

    def take_clock_ticks(self):
        if self.realtime_start is None:
            return 0
        now = int((time.monotonic() - self.realtime_start) * RTC_TICKS_PER_SECOND)
        elapsed = now - self.clock_ticks
        self.clock_ticks = now
        return elapsed

    def service_controls(self, save):
        pass

    def set_camera_active(self, active):
        pass  # The Tk viewer uses a fixed image source.

    def sample_inputs(self, tick):
        # Only the emulation thread drains these queues.
        self.synthetic_pads = 0
        if (tick >= self.last_press_end and not self.swipe
                and self.presses.empty() and self.swipes.empty()):
            return self.touch_mask
        while not self.presses.empty():
            pin = self.presses.get_nowait()
            self.press_until[pin] = tick + MINIMUM_PRESS_TICKS[pin]
            self.last_press_end = max(self.last_press_end, self.press_until[pin])
        mask = 0
        for pin, deadline in enumerate(self.press_until):
            if tick < deadline:
                mask |= 1 << pin
        self.synthetic_pads = mask & TOUCH_MASK
        mask |= self.touch_mask
        if mask & TOUCH_MASK:
            self.swipe = ()
            return mask
        step = (tick - self.swipe_start) // SWIPE_STEP_TICKS
        if self.swipe and step == len(self.swipe):
            # Release the last pad before starting a queued gesture.
            return mask
        if step >= len(self.swipe):
            if self.swipes.empty():
                self.swipe = ()
                return mask
            self.swipe = self.swipes.get_nowait()
            self.swipe_start = tick
            step = 0
        self.synthetic_pads = self.swipe[step]
        return mask | self.synthetic_pads

    def queue_swipe(self, direction):
        if not 0 <= direction < len(SWIPE_MASKS):
            return
        # Each session has a single producer (Qt receiver or Tk event loop).
        # Retain only the first pending gesture, as with the old bounded queue.
        pending = self.swipes
        if pending.empty():
            pending.put_nowait(SWIPE_MASKS[direction])

    def clear_frame(self):
        if self.frame is not None:
            self.frame = BLANK_FRAME
            self.last_changed_frame_time = 0.0

    def publish_ppu_frame(self, pixels):
        if self.frame == pixels:
            return
        tick = self.emulated_ticks
        now = time.monotonic()
        frame_ticks = tick - self.last_changed_frame_tick
        if (self.realtime_start is not None and self.last_changed_frame_time
                and 0 < frame_ticks <= ANIMATION_GAP_TICKS
                and (now - self.realtime_start) * RTC_TICKS_PER_SECOND - tick >= LATE_FRAME_TICKS):
            # Keep nearby animation steps spaced while the CPU catches up.
            due = self.last_changed_frame_time + frame_ticks / RTC_TICKS_PER_SECOND
            if due > now:
                self.closed.wait(due - now)
            if now - due < LATE_FRAME_TICKS / RTC_TICKS_PER_SECOND:
                # Preserve the schedule across small host timer overruns.
                now = due
        self.last_changed_frame_tick = tick
        self.last_changed_frame_time = now
        self.frame = pixels

    def frame_due(self):
        now = time.monotonic()
        if now < self.next_frame:
            return False
        # Keep the cadence across late wakeups, but skip missed frames after stalls.
        self.next_frame += FRAME_INTERVAL
        if self.next_frame <= now:
            self.next_frame = now + FRAME_INTERVAL
        return True


def run_window(run):
    try:
        import tkinter as tk
    except ImportError as error:
        raise RuntimeError("The preview window requires Python's Tk support") from error

    session = WindowSession()
    try:
        root = tk.Tk()
    except tk.TclError as error:
        raise RuntimeError(f"Unable to open the preview window: {error}") from error
    root.title("Tamagotchi Pix • Preview")
    root.resizable(False, False)
    scale = 3
    screen = tk.Canvas(root, width=PANEL_WIDTH * scale, height=PANEL_HEIGHT * scale,
                       background="#111111", highlightthickness=0)
    screen.pack()
    screen_image = screen.create_image(0, 0, anchor=tk.NW)
    controls = tk.Frame(root)
    controls.pack(fill=tk.X)
    swipe_surface = tk.Label(root, text="Arrow keys or drag to swipe", relief=tk.GROOVE, pady=5)
    swipe_surface.pack(fill=tk.X)
    status = tk.StringVar(value="Starting firmware…")
    tk.Label(root, textvariable=status, anchor=tk.W, padx=8).pack(fill=tk.X)
    held = set()
    swipe_origin = None
    last_frame = photo = None
    rate_sample = time.monotonic(), 0

    def set_input(source, pin, pressed):
        was_held = bool(session.touch_mask & (1 << pin))
        if pressed:
            held.add((source, pin))
        else:
            held.discard((source, pin))
        mask = 0
        for _, active_pin in held:
            mask |= 1 << active_pin
        session.touch_mask = mask
        if pressed and not was_held:
            session.presses.put(pin)

    def release_inputs(_event):
        nonlocal swipe_origin
        swipe_origin = None
        held.clear()
        session.touch_mask = 0

    def begin_swipe(event):
        nonlocal swipe_origin
        swipe_origin = event.x_root, event.y_root

    def end_swipe(event):
        nonlocal swipe_origin
        if swipe_origin is None:
            return
        x, y = swipe_origin
        swipe_origin = None
        dx, dy = event.x_root - x, event.y_root - y
        if max(abs(dx), abs(dy)) >= SWIPE_MIN_DISTANCE:
            session.queue_swipe(int(dx > 0) if abs(dx) >= abs(dy) else 2)

    swipe_surface.bind("<ButtonPress-1>", begin_swipe)
    swipe_surface.bind("<ButtonRelease-1>", end_swipe)
    root.bind("<Left>", lambda _: session.queue_swipe(0))
    root.bind("<Right>", lambda _: session.queue_swipe(1))
    root.bind("<Up>", lambda _: session.queue_swipe(2))
    root.bind("<Down>", lambda _: session.queue_swipe(2))

    for pin, (label, key) in enumerate((("A", "1"), ("B", "2"), ("C", "3"), ("Foto", "space"))):
        shortcut = "Leertaste" if key == "space" else key
        button = tk.Button(controls, text=f"{label}  [{shortcut}]")
        button.pack(side=tk.LEFT, fill=tk.X, expand=True)
        button.bind("<ButtonPress-1>", lambda _, pin=pin: set_input("pointer", pin, True))
        button.bind("<ButtonRelease-1>", lambda _, pin=pin: set_input("pointer", pin, False))
        root.bind(f"<KeyPress-{key}>", lambda _, pin=pin: set_input("key", pin, True))
        root.bind(f"<KeyRelease-{key}>", lambda _, pin=pin: set_input("key", pin, False))
    root.bind("<FocusOut>", release_inputs)

    def worker():
        try:
            session.exit_code = run(session)
        except Exception as error:
            print(f"Emulator stopped: {error}")
            session.exit_code = 1

    thread = threading.Thread(target=worker, name="Pix firmware")

    poll_ms = DISPLAY_POLL_MS

    def update():
        nonlocal last_frame, photo, rate_sample
        pixels = session.frame
        if pixels is not None and pixels != last_frame:
            header = f"P6\n{PANEL_WIDTH} {PANEL_HEIGHT}\n255\n".encode()
            photo = tk.PhotoImage(data=header + pixels, format="PPM").zoom(scale)
            screen.itemconfigure(screen_image, image=photo)
            last_frame = pixels
        if session.exit_code is not None:
            if session.fault_saved:
                status.set("Emulation gestoppt. Fehlerprotokoll gespeichert.")
            else:
                status.set("Emulation gestoppt. Details in der Konsole.")
        elif last_frame is not None:
            now = time.monotonic()
            previous_time, previous_ticks = rate_sample
            if now - previous_time >= 1:
                ticks = session.emulated_ticks
                speed = (ticks - previous_ticks) / (RTC_TICKS_PER_SECOND * (now - previous_time))
                status.set(f"Emulation · {speed:.2f}× Echtzeit")
                rate_sample = now, ticks
        root.after(poll_ms, update)

    def close():
        session.closed.set()
        root.destroy()

    root.protocol("WM_DELETE_WINDOW", close)
    root.bind("<Escape>", lambda _: close())
    timer = None
    if sys.platform == "win32":
        from ctypes import WinDLL

        winmm = WinDLL("winmm")
        if winmm.timeBeginPeriod(1) == 0:
            timer = winmm
            poll_ms = WINDOWS_DISPLAY_POLL_MS
    try:
        thread.start()
        root.after(poll_ms, update)
        root.mainloop()
    finally:
        session.closed.set()
        try:
            if thread.ident is not None:
                thread.join()
        finally:
            if timer is not None:
                timer.timeEndPeriod(1)
    return session.exit_code
