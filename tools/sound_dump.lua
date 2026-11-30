-- Capture main CPU writes as: seconds frame byte_address byte_data.
local dir = os.getenv("RD_REF_DIR") or "ref"
local duration = tonumber(os.getenv("RD_SOUND_SECONDS")) or 45
local machine = manager.machine
local space = machine.devices[":maincpu"].spaces.program
local file = assert(io.open(dir .. "/sound_commands.txt", "w"))
local frame = 0
local taps = {}

local function tap(first, last, name, reset)
  taps[#taps + 1] = space:install_write_tap(first, last, name, function(address, data, mask)
    local time = emu.time()
    if reset then
      file:write(string.format("%.9f %d %06x 00\n", time, frame, first))
    else
      for lane = 0, 3 do
        local shift = 24 - lane * 8
        if ((mask >> shift) & 255) ~= 0 then
          file:write(string.format("%.9f %d %06x %02x\n",
            time, frame, (address & ~3) + lane, (data >> shift) & 255))
        end
      end
    end
  end)
end

tap(0xc00000, 0xc007ff, "en_dpram", false)
tap(0xc80000, 0xc80003, "en_reset_clear", true)
tap(0xc80100, 0xc80103, "en_reset_assert", true)
emu.register_frame_done(function()
  if not file then return end
  frame = frame + 1
  file:flush()
  if emu.time() >= duration then
    -- Keep the tap handles alive for the entire capture.
    for _, handler in ipairs(taps) do handler:remove() end
    file:close()
    file = nil
    machine:exit()
  end
end)
