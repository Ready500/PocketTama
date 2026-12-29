# SPDX-License-Identifier: GPL-3.0-or-later
"""Isolated Sailfish preview source for devices missing Qt camera enumeration."""
import ctypes as c
import sys
import os
import time
import select

SIZE = 320 * 240 * 2
CAMERA_SYMBOLS = (
    "disconnect", "stop_preview", "unlock", "set_preview_callback_flags",
    "set_callbacks", "get_parameters", "get_number_of_cameras", "get_info",
    "connect", "lock", "set_parameters", "start_preview",
)


def pipeline(index):
    if index not in (0, 1):
        raise ValueError("Invalid lens")
    # Request system-memory NV21 on the viewfinder pad. Hardware-backed
    # DroidMedia buffers cannot be read with QVideoFrame.map().
    # DroidCamSrc negotiates the still-image pad when activating photo mode,
    # even when the application only consumes the viewfinder. Never wait for
    # a still to preroll and never trigger a hardware shutter.
    return (f"droidcamsrc camera-device={index} name=cam "
            "cam.imgsrc ! fakesink sync=false async=false "
            "cam.vfsrc ! "
            "video/x-raw,format=NV21,width=640,height=480 ! queue leaky=downstream max-size-buffers=1 ! "
            "videoscale ! videoconvert ! video/x-raw,format=YUY2,width=320,height=240,"
            "pixel-aspect-ratio=1/1 ! appsink name=frames drop=true max-buffers=1 sync=false async=false")


def pack_nv21(frame, width, height):
    # The helper only requests QVGA or VGA. Keep the two luma samples
    # and shared VU pair aligned when subsampling VGA by two.
    step = width // 320
    if (width, height) not in ((320, 240), (640, 480)) or len(frame) != width * height * 3 // 2:
        raise ValueError("Invalid NV21 preview")
    out = bytearray(SIZE)
    for row in range(240):
        y = row * step * width
        vu = width * height + row * step // 2 * width
        dest = row * 640
        out[dest:dest+640:2] = frame[y:y+width:step]
        out[dest+1:dest+640:4] = frame[vu+1:vu+width:2*step]
        out[dest+3:dest+640:4] = frame[vu:vu+width:2*step]
    return out


def raw_preview(index):
    from collections import deque
    if index not in (0, 1):
        raise ValueError("Invalid lens")
    ptr, flag, integer = c.c_void_p, c.c_bool, c.c_int
    # Mirror droidmedia/hybris.c. The Linux SDK wrapper is static and the
    # actual camera library lives in the Android linker namespace.
    try:
        bridge = c.CDLL("libhybris-common.so.1")
        load, resolve = bridge.android_dlopen, bridge.android_dlsym
    except (OSError, AttributeError):
        return 21
    load.argtypes, load.restype = [c.c_char_p, integer], ptr
    resolve.argtypes, resolve.restype = [ptr, c.c_char_p], ptr
    media = load(b"libdroidmedia.so", os.RTLD_NOW)
    if not media:
        return 22

    def bind(handle, name, result, *args):
        address = resolve(handle, name.encode("ascii"))
        if not address:
            raise AttributeError(name)
        return c.CFUNCTYPE(result, *args)(address)

    def api(name, result, *args):
        return bind(media, "droid_media_camera_" + name, result, *args)

    class Frame(c.Structure):
        _fields_ = [("data", ptr), ("size", c.c_ssize_t)]

    disconnect = api("disconnect", None, ptr)
    stop = api("stop_preview", None, ptr)
    unlock = api("unlock", flag, ptr)
    flags = api("set_preview_callback_flags", None, ptr, integer)
    register = api("set_callbacks", None, ptr, ptr, ptr)
    get = api("get_parameters", ptr, ptr)
    # Match gst_droidcamsrc_dev_update_params_locked. Libhybris redirects
    # the allocation to the host heap, so never call Bionic free here.
    free = c.CDLL(None).free
    free.argtypes, free.restype = [ptr], None

    def parameters():
        block = get(camera)
        if not block:
            return {}
        try:
            return dict(pair.split(b"=", 1) for pair in c.string_at(block).split(b";") if b"=" in pair)
        finally:
            free(block)

    deinit = bind(media, "droid_media_deinit", None)
    # droid_media_init() is the Linux wrapper. Its Android counterpart
    # has a leading underscore and returns void (droidmedia/hybris.c).
    if resolve(media, b"_droid_media_init"):
        bind(media, "_droid_media_init", None)()
    elif not bind(media, "droid_media_init", flag)():
        return 12
    camera = None
    locked = active = False
    try:
        info = (integer * 2)()
        for number in range(api("get_number_of_cameras", integer)()):
            if api("get_info", flag, ptr, integer)(info, number) and info[0] == 1 - index:
                camera = api("connect", ptr, integer)(number)
                break
        else:
            return 16
        if not camera:
            return 13
        locked = api("lock", flag, ptr)(camera)
        if not locked:
            return 17
        params = parameters()
        sizes = params.get(b"preview-size-values", params.get(b"preview-size", b"")).split(b",")
        size = next((s for s in (b"640x480", b"320x240") if s in sizes), None)
        if not size:
            return 18
        params[b"preview-format"], params[b"preview-size"] = b"yuv420sp", size
        config = b";".join(k + b"=" + v for k, v in params.items())
        if not api("set_parameters", flag, ptr, c.c_char_p)(camera, config):
            return 18
        actual = parameters()
        if actual.get(b"preview-format") != b"yuv420sp" or actual.get(b"preview-size") != size:
            return 18
        width, height = map(int, size.split(b"x"))
        expected = width * height * 3 // 2
        latest = deque(maxlen=1)

        @c.CFUNCTYPE(None, ptr, c.POINTER(Frame))
        def receive(_, memory):
            if memory and memory.contents.data and memory.contents.size == expected:
                latest.append(c.string_at(memory.contents.data, expected))

        # DroidMediaCameraCallbacks.preview_frame_cb is the tenth entry.
        callbacks = (ptr * 12)()
        callbacks[9] = c.cast(receive, ptr)
        register(camera, callbacks, None)
        flags(camera, 5)  # enable + copy out
        active = api("start_preview", flag, ptr)(camera)
        if not active:
            return 19
        deadline = time.monotonic() + 5
        while not select.select([sys.stdin], [], [], 1 / 15)[0]:
            if latest:
                sys.stdout.buffer.write(pack_nv21(latest.pop(), width, height))
                sys.stdout.buffer.flush()
                deadline = time.monotonic() + 3
            elif time.monotonic() >= deadline:
                return 20
        return 0
    finally:
        if locked:
            flags(camera, 0)
            if active:
                stop(camera)
            unlock(camera)
        if camera:
            disconnect(camera)
        deinit()


def run(index, backend):
    if backend == "raw":
        return raw_preview(index)
    if backend != "gst":
        return 78
    try:
        gst = c.CDLL("libgstreamer-1.0.so.0")
    except OSError:
        return 7
    try:
        app = c.CDLL("libgstapp-1.0.so.0")
    except OSError:
        return 8
    ptr, size = c.c_void_p, c.c_size_t

    def fn(lib, name, result, *args):
        f = getattr(lib, name)
        f.restype, f.argtypes = result, args
        return f

    fn(gst, "gst_init", None, ptr, ptr)(None, None)
    parse = fn(gst, "gst_parse_launch", ptr, c.c_char_p, ptr)
    state = fn(gst, "gst_element_set_state", c.c_int, ptr, c.c_int)
    find = fn(gst, "gst_bin_get_by_name", ptr, ptr, c.c_char_p)
    unref = fn(gst, "gst_object_unref", None, ptr)
    pull = fn(app, "gst_app_sink_try_pull_sample", ptr, ptr, c.c_uint64)
    buffer = fn(gst, "gst_sample_get_buffer", ptr, ptr)
    extract = fn(gst, "gst_buffer_extract", size, ptr, size, ptr, size)
    release = fn(gst, "gst_mini_object_unref", None, ptr)
    error = ptr()
    pipe = parse(pipeline(index).encode(), c.byref(error))
    if error.value or not pipe:
        return 2
    sink = find(pipe, b"frames")
    bus = fn(gst, "gst_element_get_bus", ptr, ptr)(pipe)
    bus_error = fn(gst, "gst_bus_pop_filtered", ptr, ptr, c.c_int)
    parse_error = fn(gst, "gst_message_parse_error", None, ptr, ptr, ptr)

    def failed():
        message = bus_error(bus, 2)  # GST_MESSAGE_ERROR
        if not message:
            return False
        # This process exits on the first failure. Keep diagnostics off the
        # binary stdout stream.
        err, debug = ptr(), c.c_char_p()
        parse_error(message, c.byref(err), c.byref(debug))
        if debug.value:
            print(debug.value.decode(errors="replace"), file=sys.stderr, flush=True)
        return True

    try:
        if not sink:
            return 3
        for target in (2, 3, 4):  # READY, PAUSED, PLAYING
            if not state(pipe, target):
                failed()
                return 10 + target
        data = c.create_string_buffer(SIZE)
        deadline = time.monotonic() + 5
        next_frame = 0
        while not select.select([sys.stdin], [], [], 0)[0]:
            sample = pull(sink, 100000000)
            if not sample:
                if failed():
                    return 15
                if time.monotonic() >= deadline:
                    return 4
                continue
            try:
                now = time.monotonic()
                if now < next_frame:
                    continue
                buf = buffer(sample)
                if not buf or extract(buf, 0, data, SIZE) != SIZE:
                    return 5
                next_frame = now + 1 / 15
                deadline = now + 3
                sys.stdout.buffer.write(data.raw)
                sys.stdout.buffer.flush()
            finally:
                release(sample)
        return 0
    finally:
        state(pipe, 1)  # GST_STATE_NULL
        unref(bus)
        if sink:
            unref(sink)
        unref(pipe)


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("0", "1"):
        sys.exit(78)
    try:
        sys.exit(run(int(sys.argv[1]), sys.argv[2]))
    except (OSError, AttributeError) as exc:
        print(exc, file=sys.stderr)
        if sys.argv[2] != "raw":
            sys.exit(6)
        name = str(exc)
        if name.startswith("droid_media_camera_"):
            symbol = name[len("droid_media_camera_"):]
            if symbol in CAMERA_SYMBOLS:
                sys.exit(30 + CAMERA_SYMBOLS.index(symbol))
        sys.exit({"droid_media_init": 24, "droid_media_deinit": 25, "free": 26}.get(name, 23))
