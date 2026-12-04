-- Replay offline time at full host speed after MAME restores the scheduler.
local catchup_seconds = tonumber(os.getenv("DMC_CATCHUP_SECONDS")) or 0
local catchup_active = false
local catchup_start, catchup_end, catchup_report
local replay_start_ms = tonumber(os.getenv("DMC_REPLAY_START_MS"))
local catchup_wall_hz = emu.osd_ticks_per_second()
local catchup_frameskip

-- Poll on the host's periodic callback, which also runs while paused.
local pause_check = 0
local pause_heartbeat = 0
emu.register_periodic(function()
    if catchup_active then return end
    local now = emu.osd_ticks()
    if now < pause_check then return end
    pause_check = now + catchup_wall_hz / 20
    local machine = manager.machine
    local request = io.open("pause-request", "r")
    if request then
        request:close()
        if not machine.paused then emu.pause() end
        if os.remove("save-request") then machine:save("auto") end
        if now >= pause_heartbeat then
            pause_heartbeat = now + catchup_wall_hz
            io.stdout:write("DMC KEEP\n")
            io.stdout:flush()
        end
    elseif machine.paused then
        emu.unpause()
    end
end)

local sleep_skip_pending, sleep_skip_done = 0, 0
local sleep_skip_ack_deadline

local function start_sleep_replay()
    local ready
    for _ = 1, 20 do
        ready = io.open("dmc-replay-v1.ready", "r")
        if ready then break end
        if not emu.wait(0.01) then return end
    end
    if not ready then return end
    ready:close()

    local machine = manager.machine
    local cpu = machine.devices[":maincpu"]
    local memory = cpu.spaces.program
    local function word(address) return memory:read_u16(address) end
    local function rtc()
        return word(0xcaf) * 3600 + word(0xcae) * 60 + word(0xcad)
    end

    -- The tested English Ver.1 sleep stage has no active care event.
    local expected = {
        [0xc88]=0x1d, [0xc89]=4, [0xcf1]=2, [0x826]=1, [0x827]=0, [0x829]=10,
        [0xcde]=0, [0xcdf]=0, [0xce0]=0, [0xce1]=0, [0xce2]=0, [0xce3]=0,
        [0xce4]=0, [0xce5]=0, [0xcf2]=0,
        [0xce6]=2, [0xce7]=2, [0xce8]=2, [0xce9]=9, [0xcea]=9,
        [0xceb]=0xffff, [0xcee]=0xffff, [0xcef]=0xffff,
    }
    local function eligible()
        for address, value in pairs(expected) do
            if word(address) ~= value then return false end
        end
        -- These two counters stay frozen while the evolution timer decreases.
        return word(0xcec) == word(0xced) and word(0xcec) >= word(0x836) and word(0xcec) <= 719
    end
    if not eligible() then return end
    local start_minute = rtc() // 60
    local deadline = math.min((rtc() + catchup_seconds) // 60, 8 * 60, start_minute + 300)
    if deadline <= start_minute + 1 then return end

    local anchor
    local tap = memory:install_write_tap(0x3054, 0x3054, "sleep replay phase", function(_, data)
        if not anchor and data == 1 and cpu.state["PC"].value == 0x5345 then
            anchor = {
                phase = machine.time.attoseconds % 500000000000000000,
                second = rtc(),
                half = word(0xcb1) % 2,
            }
        end
    end)
    for _ = 1, 70 do
        if anchor or not emu.wait(0.01) then break end
    end
    tap:remove()
    if not anchor or not eligible() then return end

    local clock = rtc()
    local minutes = deadline - clock // 60 - 1
    if minutes < 1 or word(0x836) <= minutes or word(0xcf0) <= minutes or
        word(0x837) + minutes >= 1440 then return end

    local tick, half_second = 10416666666, 500000000000000000
    local poll = 67003 * tick
    local function forecast(edges)
        local phase, second, half = anchor.phase, anchor.second, anchor.half
        for _ = 1, edges do
            local cycles
            if half == 0 then
                half, cycles = 1, 140
            else
                half, second = 0, second + 1
                if second % 3600 == 0 then cycles = 33046
                elseif second % 60 == 0 then cycles = 32988
                else cycles = 222 end
            end
            phase = phase + cycles * tick - half_second
            if phase < 0 then phase = phase + ((-phase + poll - 1) // poll) * poll end
        end
        return phase
    end
    local skipped_seconds = 60 * minutes + math.max(0, math.min(55, 57 - clock % 60))
    local edges = 2 * (deadline * 60 - anchor.second) - 1 - anchor.half
    if edges <= 2 * skipped_seconds then return end
    local delay = forecast(edges) - forecast(edges - 2 * skipped_seconds)
    local mode = 2
    if delay < 0 then mode, delay = 1, delay + poll end
    if delay == 0 then return end

    local plan = io.open("dmc-replay-v1.plan", "w")
    if not plan then return end
    local written = plan:write(("%d %d %d\n"):format(deadline, mode, delay))
    if not plan:close() or not written then
        os.remove("dmc-replay-v1.plan")
        return
    end

    memory:write_u16(0x836, word(0x836) - minutes)
    memory:write_u16(0x837, word(0x837) + minutes)
    memory:write_u16(0xcf0, word(0xcf0) - minutes)
    clock = clock + skipped_seconds
    memory:write_u16(0xcaf, clock // 3600)
    memory:write_u16(0xcae, (clock // 60) % 60)
    memory:write_u16(0xcad, clock % 60)
    sleep_skip_pending = skipped_seconds
    sleep_skip_ack_deadline = machine.time:as_double() + deadline * 60 - clock + 2
    catchup_end = catchup_end - skipped_seconds
end

local function start_catchup()
    if catchup_seconds <= 0 then return end
    local video = manager.machine.video
    catchup_start = manager.machine.time:as_double()
    catchup_end = catchup_start + catchup_seconds
    catchup_report = emu.osd_ticks() - catchup_wall_hz
    catchup_frameskip = video.frameskip
    catchup_active = true
    video.frameskip = 10
    video.throttled = false
    if os.getenv("DMC_SLEEP_REPLAY") == "1" then
        local ok, reason = coroutine.resume(coroutine.create(start_sleep_replay))
        if not ok then error(reason) end
    end
end

-- During catch-up, keep the old save available so quitting preserves the debt.
local function catchup_frame()
    if not catchup_active then return false end
    local machine = manager.machine
    local now = emu.osd_ticks()
    local remaining = catchup_end - machine.time:as_double()
    if sleep_skip_pending > 0 then
        local ack = io.open("dmc-replay-v1.ack", "r")
        if ack then
            ack:close()
            os.remove("dmc-replay-v1.ack")
            sleep_skip_done = sleep_skip_pending
            sleep_skip_pending = 0
        elseif machine.time:as_double() >= sleep_skip_ack_deadline then
            -- The existing save remains available for ordinary replay.
            io.stdout:write("DMC REPLAY RETRY\n")
            io.stdout:flush()
            machine:exit()
            return true
        end
    end
    if remaining <= 0 and sleep_skip_pending == 0 then
        catchup_active = false
        catchup_seconds = 0
        machine.video.frameskip = catchup_frameskip
        machine.video.throttled = true
        machine.sound.ui_mute = false
        os.remove("save-request")
        machine:save("auto")
        io.stdout:write("DMC CATCHUP 0\n")
        io.stdout:flush()
        return false
    end
    if now - catchup_report >= catchup_wall_hz / 4 then
        catchup_report = now
        local input = io.open("buttons", "r")
        if input then
            local key = input:read(1)
            input:close()
            if key == "q" then
                local progress = machine.time:as_double() - catchup_start + sleep_skip_done
                if sleep_skip_pending == 0 and replay_start_ms and progress >= 1 then
                    local timestamp = math.floor(progress * 1000)
                    machine:save(("pending-replay-%d"):format(timestamp))
                end
                machine:exit()
                return true
            end
        end
        io.stdout:write(("DMC CATCHUP %d\n"):format(math.max(1, math.ceil(remaining))))
        io.stdout:flush()
    end
    return true
end

