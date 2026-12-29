# SPDX-License-Identifier: GPL-3.0-or-later
def sleep_clock(clock, budget):
    """Run only the calendar to the next supported alarm, timer or end of the interval."""
    from i2c import decimal, bcd
    r = clock.registers
    timer = r[1] == 1 and r[14] == 0x82 and r[15] and list(r[9:13]) == [128]*4
    daily = r[1] == 2 and list(r[11:13]) == [128, 128] and not r[14] & 128
    if (clock.transfer_active or getattr(clock, "pending", getattr(clock, "pending_seconds", 0)) or r[0] & 32 or r[2] & 128
            or not (timer or daily)):
        raise ValueError(('unsupported clock state', bytes(r).hex()))
    for index, maximum in ((2, 59), (3, 59), (4, 23), (9, 59), (10, 23)):
        if timer and index >= 9:
            continue
        value = decimal(r[index])
        if value > maximum or bcd(value) != r[index]:
            raise ValueError('invalid BCD')
    # Never overwrite the time registers. Let the native RTC handle each
    # second boundary, including calendar rollovers and subsecond residue.
    elapsed = 0
    while elapsed < budget:
        step = min(1000 - clock.subseconds, budget - elapsed)
        if not 0 <= clock.subseconds < 1000 or step <= 0:
            raise ValueError('invalid phase')
        clock.tick(step)
        elapsed += step
        if timer:
            if not clock.subseconds:
                r[15] -= 1
                if not r[15]:
                    r[1] |= 4
                    return elapsed, True
            continue
        if not clock.subseconds and not r[2] and r[3] == r[9] and r[4] == r[10]:
            r[1] |= 8
            return elapsed, True
    return elapsed, False



def due_ms(clock):
    from i2c import decimal
    sleep_clock(clock, 0)
    if not 0 <= clock.subseconds < 1000:
        raise ValueError('invalid phase')
    r = clock.registers
    if r[1] == 1:
        seconds = r[15]
    else:
        now = decimal(r[4])*3600 + decimal(r[3])*60 + decimal(r[2])
        alarm = decimal(r[10])*3600 + decimal(r[9])*60
        seconds = (alarm - now) % 86400 or 86400
    return seconds * 1000 - clock.subseconds
