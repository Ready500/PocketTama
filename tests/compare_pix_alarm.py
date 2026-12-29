# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare Pix power cycles on temporary copies of a trusted suspension.

Use MODULES FIRMWARE JOB/00000/copy.sav --checkpoints N to replay N
consecutive saved reference intervals within a single worker. This
checks the payload and clock at every latch, including a partial final
sleep. worker seconds exclude interpreter startup and initial imports.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time


def worker():
    sys.path.insert(0, sys.argv.pop(1))
    import boot_probe
    sys.path.insert(1, str(Path(__file__).resolve().parent))
    from test_pix_alarm import sleep_clock
    from qt_session import QtSession
    from save_store import SaveStore

    total = int(sys.argv[-1])
    lab = os.environ['ALARM_TEST'] == '1'
    started = time.perf_counter()
    cycles = []
    carry = None
    load = SaveStore.load_clock
    pace = QtSession.pace
    active = 0
    expected = os.getenv('PIX_ALARM_REFERENCE')
    current_store = None
    from native_board import NativeBoard
    live = []
    run = NativeBoard.run

    def observe(board, entry, event):
        try:
            return run(board, entry, event)
        finally:
            # Pix offsets are diagnostic only. Party uses a different layout.
            data = board.cpu.mem_read(0x30001360, 0xb70)
            live.append({hex(i):int.from_bytes(data[i:i+4], 'little')
                         for i in (0x20,0xad0,0xae0,0xae4,0xb4c,0xb68)})

    NativeBoard.run = observe
    frames = []
    publish = QtSession.publish_ppu_frame

    def capture(session, pixels):
        if pixels:
            digest = hashlib.sha256(pixels).hexdigest()
            if not frames or frames[-1][1] != digest:
                frames.append((active, digest))
        return publish(session, pixels)

    def load_clock(store, clock, args):
        nonlocal carry, current_store
        current_store = store
        pending = load(store, clock, args)
        if carry is not None:
            regs, phase, remaining = carry
            if (bytes(clock.registers[:9]), clock.subseconds, pending) != (regs[:9], phase, remaining):
                raise RuntimeError('clock checkpoint mismatch')
            clock.registers[9:] = regs[9:]
            carry = None
        return pending

    def standby(session, clock, save):
        nonlocal carry
        if not session.wake_armed:
            return
        before = bytes(clock.registers).hex()
        delay, alarm = sleep_clock(clock, session.replay_remaining)
        session.replay_remaining -= delay
        regs = bytes(clock.registers)
        cycles.append(dict(active_ms=active, before=before, sleep_ms=delay,
                           after=regs.hex(), alarm=alarm, phase=clock.subseconds))
        if expected:
            path = Path(expected)/f'{len(cycles):05d}'/'state.json'
            ref = json.loads(path.read_text())
            actual = dict(before=before, sleep=delay, rtc=regs[:9].hex(),
                          phase=clock.subseconds, extension=regs[9:].hex(),
                          active=active-(cycles[-2]['active_ms'] if len(cycles)>1 else 0),
                          save=hashlib.sha256(current_store.payload).hexdigest())
            diff = {k:(v,ref[k]) for k,v in actual.items() if v != ref[k]}
            if diff:
                raise RuntimeError((str(path),diff))
        print('CYCLE', cycles[-1], file=sys.stderr, flush=True)
        if not session.replay_remaining:
            save()
            session.closed.set()
        else:
            carry = regs, clock.subseconds, session.replay_remaining

    def queue(session, ticks, loaded):
        if not loaded or not ticks:
            raise RuntimeError('expected saved NOR and positive replay')
        session.speed_fix = False
        session.start_replay(ticks)

    def advance(session, tick):
        nonlocal active
        duration = pace(session, tick)
        active += duration
        if not session.replay_remaining:
            session.closed.set()
        return duration

    QtSession.publish_ppu_frame = capture
    if os.getenv('PIX_ALARM_FRAMES') == '1':
        QtSession.frame_due = lambda self: True
    # Only the temporary worker can allow the idle path to reach P4.10.
    QtSession.alarm_lab = lab
    SaveStore.load_clock = load_clock
    QtSession.queue_clock_gap = queue
    QtSession.pace = advance
    QtSession.standby = standby
    result = boot_probe.main()
    slept = sum(c['sleep_ms'] for c in cycles)
    if active + slept != total:
        raise RuntimeError((active, slept, total))
    print('RESULT', json.dumps(dict(live=live, active=active, slept=slept, cycles=cycles,
          frames=len(frames), last_frame=frames[-1] if frames else None,
          seconds=time.perf_counter()-started)), file=sys.stderr)
    return result


def compare(modules, firmware, save, seconds, modes, checkpoints=None):
    duration = seconds*1000
    env = os.environ.copy()
    env.pop('PIX_ALARM_REFERENCE', None)
    if checkpoints is not None:
        if modes != '1' or checkpoints < 1 or save.parent.name != '00000':
            raise ValueError('expected mode 1 and starting checkpoint 00000')
        base = save.parent.parent
        duration = json.loads((base/f'{checkpoints:05d}'/'state.json').read_text())['ms']
        env['PIX_ALARM_REFERENCE'] = str(base.resolve())
    reference = None
    for mode in modes:
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            dest = folder / save.name
            for suffix in ('', '.rtc', '.flash', '.resume', '.resume.key'):
                path = Path(str(save)+suffix)
                if suffix != '.flash' or path.exists():
                    shutil.copyfile(path, Path(str(dest)+suffix))
            record = Path(str(dest)+'.rtc').read_bytes()
            if len(record) != 95 or any(record[89:93]):
                raise ValueError('expected closed active-clock save')
            stamp = int.from_bytes(record[72:80], 'little')
            cmd = [sys.executable, '-B', __file__, '--worker', str(modules), str(firmware),
                   '--qt-session', '--save-flash', str(dest), '--active-clock', str(stamp), str(duration)]
            with tempfile.TemporaryFile() as output, subprocess.Popen(
                    cmd, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=output,
                    env=dict(env, ALARM_TEST=mode)) as proc:
                proc.stdin.write(b'L\x01\x00\x00\x00\x01')
                proc.stdin.flush()
                try:
                    proc.wait(timeout=max(600, 20*(checkpoints or 0)))
                finally:
                    if proc.poll() is None:
                        proc.kill()
                        proc.wait()
                output.seek(0)
                log = output.read().decode(errors='replace')
            if proc.returncode or 'RESULT ' not in log:
                raise RuntimeError(log[-1200:])
            row = json.loads(log.split('RESULT ')[-1].splitlines()[0])
            if checkpoints is not None and len(row['cycles']) != checkpoints:
                raise RuntimeError('missing reference cycles')
            row['rtc'] = Path(str(dest)+'.rtc').read_bytes()[80:].hex()
            row['save'] = hashlib.sha256(dest.read_bytes()).hexdigest()
            row['mode'] = mode
            payload = dest.read_bytes()[72:]
            row['sample'] = {hex(i):int.from_bytes(payload[i:i+4],'little')
                             for i in (0x20,0xad0,0xae0,0xae4,0xb4c,0xb68)}
            if reference is None:
                reference = payload
            else:
                changes = [i for i,(a,b) in enumerate(zip(payload,reference)) if a!=b]
                row['changed_bytes'] = len(changes)
                row['first_changes'] = changes[:20]
                row['diff'] = [(hex(i), reference[i], payload[i]) for i in changes[:32]]
            print(json.dumps(row), flush=True)


if __name__ == '__main__':
    if sys.argv[1] == '--worker':
        sys.argv.pop(1)
        sys.exit(worker())
    if sys.argv[4] == '--checkpoints':
        compare(*map(Path, sys.argv[1:4]), 0, '1', int(sys.argv[5]))
    else:
        compare(*map(Path, sys.argv[1:4]), int(sys.argv[4]), sys.argv[5] if len(sys.argv)>5 else '10')
