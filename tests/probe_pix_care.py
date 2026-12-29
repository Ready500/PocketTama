# SPDX-License-Identifier: GPL-3.0-or-later
"""Probe the firmware-selected next wake from isolated copies of closed NOR saves."""
import os
import sys
import struct
import json
import subprocess
import shutil
import tempfile
from pathlib import Path


def worker():
    sys.path.insert(0,sys.argv.pop(1))
    import boot_probe
    from qt_session import QtSession
    from save_store import SaveStore, save_crc, valid_sector
    changes = json.loads(os.environ["CARE"])
    sys.path.insert(1, str(Path(__file__).resolve().parent))
    from test_pix_alarm import sleep_clock
    original = SaveStore.load
    original_clock = SaveStore.load_clock
    state = {}
    def load_clock(store,clock,args):
        pending=original_clock(store,clock,args)
        if 'registers' in state:
            clock.registers[9:]=state['registers'][9:]
        return pending
    SaveStore.load_clock=load_clock
    def load(store):
        original(store)
        if 'registers' in state:return
        state['store']=store
        store.payload=prepare(store,store.payload)
    def prepare(store,source):
        payload=bytearray(source)
        for base in ([0] if store.party else [0,4096]):
            offset = 0x100c if store.party else 0xfd8
            if not valid_sector(payload[base:],offset):
                raise ValueError('bad source CRC')
            for addr,value in changes.items():
                addr=int(addr,16)
                levels = (0xae4,0xae6) if store.party else (0xad4,0xad6)
                timers = (0xaf0,0xaf4) if store.party else (0xae0,0xae4,0xb84,0xb8c)
                if addr not in levels + timers:
                    raise ValueError('unsupported field')
                struct.pack_into('<H' if addr in levels else '<I',payload,base+addr,value)
            crc=save_crc(payload[base:base+offset])
            struct.pack_into('<HH',payload,base+offset,crc,crc^65535)
        return bytes(payload)
    old_flash=SaveStore.load_flash
    def load_flash(store,minimum):
        sectors=old_flash(store,minimum)
        if store.party and 'registers' not in state:
            store.party_copy=prepare(store,store.party_copy)
            sectors.update(store.party_sectors())
        return sectors
    SaveStore.load_flash=load_flash
    SaveStore.load=load
    def stop(session,clock,save):
        data=state['store'].payload
        if not state['store'].party:print('MISSED',data[0xb4c],file=sys.stderr)
        off=16 if state['store'].party else 0
        print('WAKE',session.clock_ticks,bytes(clock.registers).hex(),struct.unpack_from('<HH',data,0xad4+off),[int.from_bytes(data[i+off:i+off+4],'little') for i in (0xae0,0xae4,0xb84,0xb8c)],file=sys.stderr)
        if 'registers' not in state and os.getenv('FOLLOW')=='1':
            elapsed,fired=sleep_clock(clock,session.replay_remaining)
            if not fired:raise ValueError('no alarm in budget')
            session.replay_remaining-=elapsed
            state['registers']=bytes(clock.registers)
            return
        session.closed.set()
    QtSession.alarm_lab=True
    QtSession.standby=stop
    QtSession.queue_clock_gap=lambda self,ticks,loaded:self.start_replay(ticks)
    pace=QtSession.pace
    def advance(session,tick):
        elapsed=pace(session,tick)
        if not session.replay_remaining:
            session.closed.set()
        return elapsed
    QtSession.pace=advance
    return boot_probe.main()


def probe(modules,fw,save,changes,party=False):
    with tempfile.TemporaryDirectory() as folder:
        dest=Path(folder)/'copy.sav'
        for ext in ('','.rtc','.flash'):
            path=Path(str(save)+ext)
            if path.exists():
                shutil.copyfile(path,Path(str(dest)+ext))
        stamp=int.from_bytes(Path(str(dest)+'.rtc').read_bytes()[72:80],'little')
        cmd=[sys.executable,'-B',__file__,'--worker',modules,fw,'--qt-session','--save-flash',str(dest),'--active-clock',str(stamp),'86400000']
        with subprocess.Popen(cmd,stdin=subprocess.PIPE,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE,env=dict(os.environ,CARE=json.dumps(changes))) as proc:
            proc.stdin.write(bytes([76,1,0,0,0,1]))
            proc.stdin.flush()
            log=proc.stderr.read().decode(errors='replace')
            if proc.wait() or 'WAKE ' not in log:raise RuntimeError(log[-450:])
        if os.getenv('FOLLOW')=='1' and log.count('WAKE ')!=2:raise RuntimeError(log[-450:])
        line=' / '.join(l for l in log.splitlines() if l.startswith(('WAKE ','MISSED ')))
        print(changes,line,flush=True)


if __name__=='__main__':
    if sys.argv[1]=='--worker':
        sys.argv.pop(1)
        sys.exit(worker())
    for case in json.loads(sys.argv[4]):
        probe(sys.argv[1],sys.argv[2],sys.argv[3],case,len(sys.argv)>5)
