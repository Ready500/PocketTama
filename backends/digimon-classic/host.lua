local machine = manager.machine
local root = assert(machine.devices[":"])
local port = assert(machine.ioport.ports[":K0"])
local buttons = {port:field(4), port:field(2), port:field(1)}
local model = emu.romname()
local classic_tama = model == "tama" or model == "tamag2" or model == "tamaang"
if model == "tamaang" then buttons[4] = port:field(8) end
local artwork = assert(root:memregion("screen"))
local svg = artwork:read(0, artwork.size)
local outputs, by_name = {}, {}
if classic_tama or classic_english_pixels then
    for name in svg:gmatch("<title[^>]*>%s*(%d+%.%d+)%s*</title%s*>") do
        if not by_name[name] then
            outputs[#outputs + 1] = root:output(name)
            by_name[name] = #outputs
        end
    end
end
local english_pixels = #outputs == 520 and classic_english_pixels and classic_english_pixels(by_name)
local segment_frames = english_pixels or
    (classic_tama and #outputs == 520 and os.getenv("DMC_TAMA_SEGMENTS") == "1")
if #outputs ~= 520 then
    outputs = {}
    for common = 0, 15 do
        for segment = 0, 50 do
            outputs[#outputs + 1] = root:output(("%d.%d"):format(common, segment))
        end
    end
end
local zlib = require("zlib")
local hex = {}
for byte = 0, 255 do hex[string.char(byte)] = ("%02x"):format(byte) end
local frame, previous_mask = 0, 0
local previous = {}
local input_offset = 0
local release_after = {}

-- Capture the actual one-bit speaker after MAME resamples its output.
local mono = assert(machine.sounds[":mono"])
mono.hook = true
emu.register_sound_update(function(streams)
    if catchup_active then return end
    local channels = streams[":mono"]
    local samples = channels and channels[1]
    if not samples or #samples == 0 then return end
    local pcm = {}
    for i, sample in ipairs(samples) do
        local value = math.floor(math.max(-1, math.min(1, sample)) * 32767)
        pcm[i] = string.pack("<i2", value)
    end
    io.stdout:write("DMC PCM ", (table.concat(pcm):gsub(".", hex)), "\n")
    io.stdout:flush()
end)

io.stdout:write("DMC SVG ", (svg:gsub(".", hex)), "\n")
io.stdout:flush()

digimon_classic_host = emu.add_machine_frame_notifier(function()
    if catchup_frame and catchup_frame() then return end
    frame = frame + 1
    local state = io.open("buttons", "r")
    local input = state and state:read(1)
    if state then state:close() end
    if input == "q" then
        for _, button in ipairs(buttons) do button:clear_value() end
        machine:save("auto")
        machine:exit()
        return
    end
    if os.remove("save-request") then machine:save("auto") end
    local mask = tonumber(input or "", 16) or previous_mask
    if classic_tama and os.getenv("DMC_ASYNC_INPUT") == "1" then
        mask = previous_mask
        local events = io.open("button-events", "rb")
        if events then
            events:seek("set", input_offset)
            local next_mask = tonumber(events:read(1) or "", 16)
            events:close()
            if next_mask then
                local ready = true
                for i = 1, #buttons do
                    local bit = 1 << (i - 1)
                    if (previous_mask & bit) ~= 0 and (next_mask & bit) == 0 and
                       frame < release_after[i] then
                        ready = false
                    end
                end
                if ready then
                    input_offset = input_offset + 1
                    mask = next_mask
                end
            end
        end
    end
    if mask ~= previous_mask then
        for i, button in ipairs(buttons) do
            local bit = 1 << (i - 1)
            if (mask & bit) ~= (previous_mask & bit) then
                if (mask & bit) ~= 0 then
                    button:set_value(1)
                    -- Give the LCD firmware time to sample a short host tap.
                    release_after[i] = frame + 4
                else
                    button:clear_value()
                end
            end
        end
        previous_mask = mask
    end
    -- Sample the Tamagotchi LCD on every hardware refresh. The pre-existing
    -- Digimon snapshot cadence stays lower.
    if not classic_tama and frame % 3 ~= 0 then return end
    local dirty = false
    for index, output in ipairs(outputs) do
        local value = output:get()
        if previous[index] ~= value then
            previous[index] = value
            dirty = true
        end
    end
    if dirty and segment_frames then
        local bits = {}
        for index, value in ipairs(previous) do bits[index] = value == 0 and "0" or "1" end
        if english_pixels then classic_english_frame(bits, english_pixels) end
        io.stdout:write("DMC SEGMENTS ", table.concat(bits), "\n")
        io.stdout:flush()
    elseif dirty then
        local width, height = machine.video:snapshot_size()
        local pixels = machine.video:snapshot_pixels()
        local compressed = zlib.deflate(1)(pixels, "finish")
        io.stdout:write(("DMC IMAGE %d %d "):format(width, height), (compressed:gsub(".", hex)), "\n")
        io.stdout:flush()
    elseif frame % 15 == 0 then
        io.stdout:write("DMC KEEP\n")
        io.stdout:flush()
    end
end)

-- Let the Lua host subscribe before restoring MAME's saved scheduler.
local slot = os.getenv("DMC_SAVE_SLOT") or "auto"
local saved = io.open("sta/" .. emu.romname() .. "/" .. slot .. ".sta", "rb")
if saved then
    saved:close()
    if start_catchup then
        classic_restore_subscription = emu.add_machine_post_load_notifier(start_catchup)
    end
    machine:load(slot)
end
