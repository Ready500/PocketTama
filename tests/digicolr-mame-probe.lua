-- Run with MAME's -autoboot_script option and the digicolr machine.
local machine = manager.machine
local screen = assert(machine.screens[":screen"])
local port = assert(machine.ioport.ports[":PORTA"])
local frame = 0
local buttons = {A = 0x0008, B = 0x0010, C = 0x0020}
local presses = {[61] = "C", [181] = "A", [241] = "B", [301] = "C"}
local releases = {[121] = "C", [199] = "A", [259] = "B", [319] = "C"}
local checkpoints = {[60] = true, [120] = true, [180] = true, [200] = true,
                     [240] = true, [260] = true, [300] = true, [320] = true,
                     [480] = true}
local previous
local function sample()
    local pixels, width, height = screen:pixels()
    local first, differing, counted = nil, 0, 0
    for pixel in pixels:gmatch("....") do
        first = first or pixel
        counted = counted + 1
        if pixel ~= first then differing = differing + 1 end
    end
    print(("LCD frame=%d %dx%d samples=%d differing=%d changed=%s"):format(
        frame, width, height, counted, differing, tostring(pixels ~= previous)))
    machine.video:snapshot()
    previous = pixels
end

digicolr_probe_subscription = emu.add_machine_frame_notifier(function()
    frame = frame + 1
    local press, release = presses[frame], releases[frame]
    if press then
        assert(port:field(buttons[press])):set_value(1)
        print(("Pressed %s at frame %d"):format(press, frame))
    end
    if release then
        assert(port:field(buttons[release])):clear_value()
        print(("Released %s at frame %d"):format(release, frame))
    end
    if checkpoints[frame] then sample() end
end)
