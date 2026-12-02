-- Test all three Digital Monster sets with the hh_e0c6200 driver.
local machine = manager.machine
local port = assert(machine.ioport.ports[":K0"])
local frame = 0
local active = {
    [90] = port:field(0x04), [150] = port:field(0x02), [210] = port:field(0x01),
    [270] = port:field(0x04), [330] = port:field(0x02), [390] = port:field(0x01),
}
local button
local previous
local root = assert(machine.devices[":"])
local outputs = {}
for common = 0, 15 do
    for segment = 0, 50 do
        outputs[#outputs + 1] = root:output(("%d.%d"):format(common, segment))
    end
end
digimon_classic_probe = emu.add_machine_frame_notifier(function()
    frame = frame + 1
    if active[frame] then
        button = active[frame]
        button:set_value(1)
    elseif button and frame % 60 == 40 then
        button:clear_value()
        button = nil
    end
    if frame % 30 ~= 0 then return end
    local segments = {}
    for index, output in ipairs(outputs) do
        segments[index] = output:get() ~= 0 and "1" or "0"
    end
    local state = table.concat(segments)
    if state ~= previous then
        local _, lit = state:gsub("1", "")
        print(("LCD frame=%d lit=%d"):format(frame, lit))
        machine.video:snapshot()
        previous = state
    end
end)
