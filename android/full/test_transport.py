# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the APK's Python adapter against the RC137 native test library."""
import socket, sys, os, struct, tempfile, time, threading, json, zipfile
from pathlib import Path
src=Path(sys.argv[1])
sys.path.insert(0,str(src))
import pix_worker, qt_session
from types import SimpleNamespace
# Windows uses Winsock handles instead of POSIX descriptors.
if os.name=='nt':
    qt_session.os=SimpleNamespace(read=lambda fd,n: receive(fd,n))
    def receive(fd,n):
        s=socket.socket(fileno=fd)
        try:return s.recv(n)
        finally:s.detach()
def launch(fw,save,park):
    host,guest=socket.socketpair()
    host.settimeout(30)
    def send(k,data=b''):host.sendall(struct.pack('<cI',k,len(data))+data)
    result=[]
    args=[str(fw),'--qt-session','--save-flash',str(save),'--active-clock','0','0']
    fd=guest.detach()
    t=threading.Thread(target=lambda:result.append(pix_worker.run(fd,json.dumps(args),sys.argv[2])),daemon=True)
    t.start()
    send(b'W',b'\0');send(b'T',b'\1');send(b'G',b'\1');send(b'F',b'\1')
    stream=host.makefile('rb')
    ticks=[];replay=[];frames=pcm=0
    while True:
        k,size=struct.unpack('<cI',stream.read(5))
        p=stream.read(size)
        if k==b'f':
            assert size==49160
            frames+=1
        if k==b'a':pcm+=(size-8)//2
        if k==b'R':replay.append(struct.unpack('<I',p)[0])
        if k==b'T':
            ticks.append(struct.unpack('<QQQQ',p))
            if len(ticks)==4 and park:
                send(b'H');time.sleep(2);send(b'H',struct.pack('<I',2000))
            if len(ticks)>=9:break
    send(b'Q');host.shutdown(socket.SHUT_WR)
    while stream.read(65536):pass
    t.join(5);stream.close();host.close()
    print(fw.name,result,frames,pcm,replay,ticks[0],ticks[-1],flush=True)
    assert result==[0] and frames and pcm and save.exists()
    assert not park or (replay and replay[-1]==0 and max(replay)>=2)
    assert all(abs((b[0]-a[0])*1000-(b[1]-a[1]))<=1000 for a,b in zip(ticks,ticks[1:]))
    return ticks[0],ticks[-1]
with tempfile.TemporaryDirectory() as tmp:
    for archive,entry in [('tamapix.zip','25q64.u5'),('tamagotchi-pix.zip','fw_pix_wave2_v3.BIN'),('tamagotchi-pix.zip','fw_pix_party.BIN')]:
        with zipfile.ZipFile(Path(sys.argv[3])/archive) as z:
            fw=Path(tmp)/entry
            fw.write_bytes(z.read(entry))
        save=fw.with_suffix('.tamasave')
        _,last=launch(fw,save,True)
        # Restore from a separate location, including RTC and flash companions.
        restored=Path(tmp)/"restored"/save.name
        restored.parent.mkdir(exist_ok=True)
        for part in save.parent.glob(save.name+"*"):
            (restored.parent/part.name).write_bytes(part.read_bytes())
        first,_=launch(fw,restored,False)
        assert first[0]>=last[0] and first[1]>=last[1],(first,last)
