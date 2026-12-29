# SPDX-License-Identifier: GPL-3.0-or-later
"""Clock domains for the Pix CPU, board milliseconds, and SysTick."""

DEFAULT_CLOCK_HZ = 96_000_000
BOARD_HZ = 1000


def ceil_div(numerator, denominator):
    return (numerator + denominator - 1) // denominator


class ClockDomains:
    def __init__(self, cpu_hz, timer_hz, cpu_cycles_per_instruction):
        self.cpu_hz = cpu_hz
        self.cpu_steps = cpu_cycles_per_instruction
        self.timer_steps = cpu_cycles_per_instruction * timer_hz
        board_step, remainder = divmod(cpu_hz, self.cpu_steps * BOARD_HZ)
        self.board_step = 0 if remainder else board_step
        self.timer_step = 0
        self.board_epoch = None
        self.board_ticks = 0
        self.board_deadline = None
        self.control = self.reload = 0
        self.timer_edge = self.timer_deadline = None
        self.flag = False

    def write(self, offset, value, instruction):
        if offset == 0:
            previous = self.control
            self.control = value & 7
            if not self.control & 1:
                self.timer_edge = self.timer_deadline = None
            elif not previous & 1 or (previous ^ self.control) & 4:
                self.set_timer_edge(instruction * self.timer_steps + self.period())
            if self.control & 1 and self.board_epoch is None:
                self.board_epoch = instruction
                self.update_board_deadline()
        elif offset == 4:
            self.reload = value & 0xffffff
        elif offset == 8:
            self.flag = False
            if self.control & 1:
                self.set_timer_edge(instruction * self.timer_steps + self.period())
        if offset in (0, 4):
            step, remainder = divmod(self.period(), self.timer_steps)
            self.timer_step = 0 if remainder else step

    def set_timer_edge(self, edge):
        self.timer_edge = edge
        self.timer_deadline = ceil_div(edge, self.timer_steps)

    def period(self):
        return (self.reload + 1) * (1 if self.control & 4 else 8) * self.cpu_hz

    def read(self, offset, instruction):
        if offset == 0:
            value = self.control | (int(self.flag) << 16)
            self.flag = False
            return value
        if offset == 8 and self.timer_edge is not None:
            remaining = max(0, self.timer_edge - instruction * self.timer_steps)
            divider = 1 if self.control & 4 else 8
            return min(self.reload, max(0, ceil_div(remaining, self.cpu_hz * divider) - 1))
        return None

    def timer_elapsed(self, instruction):
        if self.timer_deadline is None or instruction < self.timer_deadline:
            return False
        # An integral period preserves the phase of a fractional first edge.
        # Delayed service still needs the full missed-period calculation.
        if self.timer_step and instruction == self.timer_deadline:
            self.timer_edge += self.timer_step * self.timer_steps
            self.timer_deadline += self.timer_step
            self.flag = True
            return bool(self.control & 2)
        current = instruction * self.timer_steps
        period = self.period()
        self.set_timer_edge(self.timer_edge + ((current - self.timer_edge) // period + 1) * period)
        self.flag = True
        return bool(self.control & 2)

    def board_elapsed(self, instruction):
        if self.board_deadline is None or instruction < self.board_deadline:
            return 0
        if self.board_step and instruction == self.board_deadline:
            self.board_ticks += 1
            self.board_deadline += self.board_step
            return 1
        ticks = ((instruction - self.board_epoch) * self.cpu_steps * BOARD_HZ) // self.cpu_hz
        elapsed = ticks - self.board_ticks
        if elapsed:
            self.board_ticks = ticks
            self.update_board_deadline()
        return elapsed

    def update_board_deadline(self):
        self.board_deadline = self.board_epoch + ceil_div(
            (self.board_ticks + 1) * self.cpu_hz, self.cpu_steps * BOARD_HZ
        )

    def deadline(self, never):
        timer = never if self.timer_deadline is None else self.timer_deadline
        if self.board_deadline is None:
            return timer
        return min(timer, self.board_deadline)
