-- MAME -autoboot_script entry point for the Digital Monster Color host.
-- The host answers each DMC line with an A/B/C bitmask or "quit".
local machine = manager.machine
local port = assert(machine.ioport.ports[":PORTA"])
local buttons = {assert(port:field(0x0008)), assert(port:field(0x0010)), assert(port:field(0x0020))}
local displayed
local previous_mask = 0
local async_input = os.getenv("DMC_ASYNC_INPUT") == "1"

-- Read the controller's RAM rather than MAME's alternating screen bitmaps.
-- Digimon Color's visible RGB565 region starts at controller row 18.
local lcd_items = assert(machine.devices[":lcdc"]).items
local ram = emu.item(assert(lcd_items["0/m_displaybuffer"]))
local sleep = emu.item(assert(lcd_items["0/m_sleep"]))
local enabled = emu.item(assert(lcd_items["0/m_displayon"]))
local command = emu.item(assert(lcd_items["0/m_command"]))
local step = emu.item(assert(lcd_items["0/m_commandstep"]))
local x = emu.item(assert(lcd_items["0/m_posx"]))
local y = emu.item(assert(lcd_items["0/m_posy"]))
local hex = {}
for byte = 0, 255 do
    hex[string.char(byte)] = ("%02x"):format(byte)
end
local latest = ""
local last_command, last_step, last_x, last_y
local quiet_samples = 0
local copied = false
local rows = {}
local function sample_lcd()
    while true do
        if not catchup_active then
            local cmd, count, column, row = command:read(0), step:read(0), x:read(0), y:read(0)
            if cmd ~= last_command or count ~= last_step or column ~= last_x or row ~= last_y then
                quiet_samples, copied = 0, false
            elseif quiet_samples < 3 then
                quiet_samples = quiet_samples + 1
            end
            last_command, last_step, last_x, last_y = cmd, count, column, row
            if sleep:read(0) ~= 0 or enabled:read(0) == 0 then
                latest, copied = "", false
            elseif quiet_samples == 3 and not copied then
                for line = 1, 96 do
                    rows[line] = ram:read_block((line + 17) * 1024, 192)
                end
                latest, copied = table.concat(rows), true
            end
        end
        -- MAME resumes pending waits with false when the machine stops.
        if not emu.wait(catchup_active and 0.05 or 0.001) then return end
    end
end
local function start_sampler()
    digicolr_lcd_sampler = coroutine.create(sample_lcd)
    local ok, err = coroutine.resume(digicolr_lcd_sampler)
    assert(ok, err)
end
start_sampler()

-- The Digimon buzzer is driven by PWM0 configured from timer B.
local cpu = machine.devices[":maincpu"]
local space = assert(cpu.spaces.program)
local keep_lcd_on = false
if async_input and os.getenv("DMC_ALLOW_LCD_IDLE_PATCH") == "1" and
    space:read_u16(0x203825) == 0x965d and space:read_u16(0x203829) == 0xd6e4 then
    -- Ignore the verified daytime idle transition from home to LCD standby.
    -- Nighttime sleep and offline replay keep their original firmware path.
    digicolr_idle_lcd_tap = space:install_write_tap(0x0c88, 0x0c88, "idle LCD request", function(_, data)
        if keep_lcd_on and not catchup_active and data == 0x1d and
            cpu.state.PC.value == 0x20382a and space:read_u16(0x0cf1) == 0 and
            space:read_u16(0x0c88) == 4 then
            return 4
        end
    end)
end
local timer_reload = 0
local pulse_start
local pulses = {}
local audio_rate = tonumber(os.getenv("DMC_LIVE_AUDIO_RATE"))
local host_pwm = os.getenv("DMC_HOST_PWM") == "1"
local audio_edges, audio_cursor, audio_step, audio_phase = {}, 0, 0, 0
local audio_gate, audio_gain, audio_target = 0, 0, 0
local pwm_enabled = false
local smoothing = audio_rate and 1 - math.exp(-1 / (0.0015 * audio_rate))
local function update_audio_gate(now)
    local reload = pwm_enabled and timer_reload or 0
    if reload ~= audio_gate then
        if catchup_active then return end
        if host_pwm then io.stdout:write(("DMC PWM %d\n"):format(reload))
        else audio_edges[#audio_edges + 1] = {math.floor(now * audio_rate), reload} end
        audio_gate = reload
    end
end
digicolr_timer_tap = space:install_write_tap(0x3012, 0x3012, "digicolr timer B", function(_, data)
    timer_reload = data
    if audio_rate then update_audio_gate(machine.time:as_double()) end
end)
digicolr_pwm_tap = space:install_write_tap(0x3020, 0x3020, "digicolr PWM0", function(_, data)
    local now = machine.time:as_double()
    if audio_rate then
        pwm_enabled = data >> 8 == 2
        update_audio_gate(now)
        return
    end
    if data >> 8 == 2 and timer_reload ~= 0 then
        pulse_start = {time = now, reload = timer_reload}
    elseif data == 0 and pulse_start then
        local duration = math.floor((now - pulse_start.time) * 1000000 + 0.5)
        if duration > 0 and duration <= 1000000 then
            pulses[#pulses + 1] = ("DMC BEEP %d %d\n"):format(pulse_start.reload, duration)
        end
        pulse_start = nil
    end
end)

local function live_audio()
    local target = math.floor(machine.time:as_double() * audio_rate)
    if target <= audio_cursor then return end
    -- The timestamps come from the emulated PWM writes. Do not wait for a
    -- pulse to finish before playing its first block.
    local pcm, edge_index = {}, 1
    for sample_index = audio_cursor, target - 1 do
        local edge = audio_edges[edge_index]
        while edge and edge[1] <= sample_index do
            local frequency = edge[2] > 0 and 24000000 / (65536 - edge[2]) or 0
            audio_target = frequency > 0 and frequency < audio_rate / 2 and 9000 or 0
            if audio_target > 0 then audio_step = frequency / audio_rate end
            edge_index = edge_index + 1
            edge = audio_edges[edge_index]
        end
        local value = 0
        audio_gain = audio_gain + (audio_target - audio_gain) * smoothing
        if audio_gain > 0.5 then
            value = math.floor(audio_gain * math.sin(audio_phase * 6.283185307179586))
            audio_phase = (audio_phase + audio_step) % 1
        end
        pcm[#pcm + 1] = string.pack("<i2", value)
    end
    local remaining = {}
    for i = edge_index, #audio_edges do remaining[#remaining + 1] = audio_edges[i] end
    audio_edges = remaining
    audio_cursor = target
    io.stdout:write("DMC PCM ", (table.concat(pcm):gsub(".", hex)), "\n")
end

local function set_buttons(mask)
    for i, button in ipairs(buttons) do
        local bit = 1 << (i - 1)
        if (mask & bit) ~= (previous_mask & bit) then
            if (mask & bit) ~= 0 then
                button:set_value(1)
            else
                button:clear_value()
            end
        end
    end
    previous_mask = mask
end

local wall_hz = emu.osd_ticks_per_second()
local window_wall, window_emu, previous_wall
local timing_ticks, longest_gap = 0, 0
local function report_timing()
    local wall = emu.osd_ticks()
    if previous_wall then
        timing_ticks = timing_ticks + 1
        longest_gap = math.max(longest_gap, wall - previous_wall)
        if timing_ticks == 300 then
            local now = machine.time:as_ticks(1000000)
            io.stdout:write(("DMC TIMING %d %d %d\n"):format(
                now - window_emu,
                math.floor((wall - window_wall) * 1000000 / wall_hz + 0.5),
                math.floor(longest_gap * 1000000 / wall_hz + 0.5)))
            window_wall, window_emu = wall, now
            timing_ticks, longest_gap = 0, 0
        end
    else
        window_wall, window_emu = wall, machine.time:as_ticks(1000000)
    end
    previous_wall = wall
end

digicolr_host_subscription = emu.add_machine_frame_notifier(function()
    local was_catching = catchup_active
    if catchup_frame and catchup_frame() then return end
    if was_catching then
        if audio_rate then audio_cursor = math.floor(machine.time:as_double() * audio_rate) end
        update_audio_gate(machine.time:as_double())
        previous_wall = nil
    end
    report_timing()
    if audio_rate and not host_pwm then live_audio()
    elseif not audio_rate then
        for _, pulse in ipairs(pulses) do io.stdout:write(pulse) end
        if #pulses > 0 then pulses = {} end
    end
    if latest == displayed then
        io.stdout:write("DMC KEEP\n")
    else
        if latest == "" then
            io.stdout:write("DMC BLACK\n")
        elseif not displayed or displayed == "" then
            io.stdout:write("DMC RGB565 ", (latest:gsub(".", hex)), "\n")
        else
            local changed = {}
            for row = 0, 95 do
                local offset = row * 192
                local data = latest:sub(offset + 1, offset + 192)
                if data ~= displayed:sub(offset + 1, offset + 192) then
                    changed[#changed + 1] = {row, data}
                end
            end
            if #changed == 96 then
                io.stdout:write("DMC RGB565 ", (latest:gsub(".", hex)), "\n")
            else
                local packet = {"DMC ROWS "}
                for _, row in ipairs(changed) do
                    packet[#packet + 1] = hex[string.char(row[1])]
                    packet[#packet + 1] = row[2]:gsub(".", hex)
                end
                packet[#packet + 1] = "\n"
                io.stdout:write(table.concat(packet))
            end
        end
        displayed = latest
    end
    io.stdout:flush()

    local response
    if async_input then
        local input = io.open("buttons", "r")
        if not input then return end
        response = input:read(1)
        keep_lcd_on = input:read(1) == "1"
        input:close()
        if not response then return end
    else
        response = io.stdin:read("*l")
    end
    if response == nil or response == "quit" or response == "q" then
        set_buttons(0)
        if async_input then machine:save("auto") end
        machine:exit()
        return
    end
    if async_input and os.remove("save-request") then machine:save("auto") end
    local mask = tonumber(response)
    if mask and math.type(mask) == "integer" and mask >= 0 and mask <= 7 then
        set_buttons(mask)
    else
        set_buttons(0)
    end
end)

if async_input then
    digicolr_restore_subscription = emu.add_machine_post_load_notifier(function()
        displayed, latest, copied, quiet_samples = nil, "", false, 0
        last_command, last_step, last_x, last_y = nil, nil, nil, nil
        if audio_rate then audio_cursor = math.floor(machine.time:as_double() * audio_rate) end
        audio_edges, audio_step, audio_phase = {}, 0, 0
        audio_gate, audio_gain, audio_target = 0, 0, 0
        pwm_enabled, timer_reload = false, 0
        if catchup_active then return end
        if host_pwm then io.stdout:write("DMC PWM 0\n") end
        previous_wall, timing_ticks, longest_gap = nil, 0, 0
        start_sampler()
        if start_catchup then start_catchup() end
    end)
    local slot = os.getenv("DMC_SAVE_SLOT") or "auto"
    local saved = io.open("sta/" .. emu.romname() .. "/" .. slot .. ".sta", "rb")
    if saved then
        saved:close()
        machine:load(slot)
    end
end
