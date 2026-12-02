-- Start via gpce4-boot-probe.ps1. These taps observe the emulated bus.
local machine = manager.machine
local space = assert(machine.devices[":maincpu"].spaces.program)
local registers = {
    {0x3000, 0x300b, "GPIO"},
    {0x300f, 0x3016, "I/O clock and timers"},
    {0x3020, 0x3023, "PWM"},
    {0x3030, 0x3030, "System clock"},
    {0x3040, 0x3043, "DAC"},
    {0x3090, 0x3095, "SPI2"},
}
local stats = {}
local taps = {}
local function observe(direction, address, value, mask)
    local key = ("%s %04x"):format(direction, address)
    local entry = stats[key]
    if not entry then
        entry = {count = 0, samples = 0}
        stats[key] = entry
    end
    entry.count = entry.count + 1
    if value ~= entry.last and entry.samples < 12 then
        entry.samples = entry.samples + 1
        print(("BUS %d us %s data=%04x mask=%04x"):format(
            machine.time:as_ticks(1000000), key, value, mask))
    end
    entry.last = value
end

for _, register in ipairs(registers) do
    local first, last, label = table.unpack(register)
    taps[#taps + 1] = space:install_write_tap(first, last, label, function(address, value, mask)
        observe("W", address, value, mask)
    end)
end
for _, address in ipairs({0x3000, 0x3004, 0x3008, 0x3094}) do
    taps[#taps + 1] = space:install_read_tap(address, address, "GPIO or SPI data", function(offset, value, mask)
        observe("R", offset, value, mask)
    end)
end

gpce4_trace_stop = emu.add_machine_stop_notifier(function()
    local keys = {}
    for key in pairs(stats) do keys[#keys + 1] = key end
    table.sort(keys)
    for _, key in ipairs(keys) do
        print(("BUS_TOTAL %s %d"):format(key, stats[key].count))
    end
    print("BUS_TRACE_COMPLETE")
    -- Keep the tap handles reachable until the machine stops.
    for _, tap in ipairs(taps) do tap:remove() end
end)

dofile("lcd-probe.lua")
