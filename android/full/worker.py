# SPDX-License-Identifier: GPL-3.0-or-later
import json, os, socket, threading, sys, time

current_session=None

def pulse():
    session=current_session
    if session is not None:
        with session.commands:
            session.commands.notify_all()

def run(fd, args, lib):
    with socket.socket(fileno=fd) as peer:
        os.environ["PIX_LIBRARY"]=lib
        if lib.endswith("/libpix.so"):
            import camera_image, android_album
            camera_image.decode_jpeg_yuyv = android_album.decoder(
                os.path.join(os.path.dirname(lib), "libPocketTama_arm64-v8a.so"))
        import boot_probe, qt_session
        if hasattr(sys, "getandroidapilevel") and not hasattr(time, "CLOCK_BOOTTIME"):
            from java import jclass
            clock = jclass("android.os.SystemClock")
            qt_session.standby_time = lambda: clock.elapsedRealtimeNanos() / 1e9
        def interactive(callback, output):
            global current_session
            with peer.makefile('rb', buffering=0) as source:
                class Writer:
                    def write(self, data):
                        peer.sendall(data)
                    def flush(self):
                        pass
                session=current_session=qt_session.QtSession(source,Writer())
                thread=threading.Thread(target=session.receive,daemon=True)
                thread.start()
                try:
                    return callback(session)
                finally:
                    current_session=None
                    session.closed.set()
                    try: peer.shutdown(socket.SHUT_RD)
                    except OSError: pass
                    thread.join(2)
        qt_session.run_qt=interactive
        return boot_probe.main(json.loads(args))
