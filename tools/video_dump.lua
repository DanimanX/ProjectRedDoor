-- SPDX-License-Identifier: MIT
-- Capture Elevator Action Returns video state from MAME's Lua console or autoboot script.
-- RD_REF_DIR is an existing output directory. RD_FRAMES is a comma-separated frame list.

local dir = os.getenv("RD_REF_DIR") or "ref"
if dir:sub(1, 1) ~= "/" then
    dir = assert(os.getenv("PWD"), "Set RD_REF_DIR to an absolute path") .. "/" .. dir
end

local wanted, last = {}, 0
for digits in (os.getenv("RD_FRAMES") or "300,700,1100,1500"):gmatch("%d+") do
    local frame = tonumber(digits)
    wanted[frame] = true
    last = math.max(last, frame)
end
assert(last > 0, "RD_FRAMES must contain a positive frame number")

local machine = manager.machine
local mem = machine.devices[":maincpu"].spaces.program
local screen = machine.screens[":screen"]
local ctrl = {}

local control_tap = mem:install_write_tap(0x660000, 0x66001f, "video control",
    function(offset, data, mask)
        local addr = offset & ~3
        ctrl[addr] = ((ctrl[addr] or 0) & ~mask) | (data & mask)
    end)

local regions = {
    {"pal", 0x440000, 0x8000}, {"spr", 0x600000, 0x10000},
    {"pf", 0x610000, 0xc000}, {"text", 0x61c000, 0x2000},
    {"chr", 0x61e000, 0x2000}, {"line", 0x620000, 0x10000},
    {"pivot", 0x630000, 0x10000}, {"wram", 0x400000, 0x20000},
}

local function dump_region(path, start, size)
    local f = assert(io.open(path, "wb"))
    for addr = start, start + size - 1, 4 do
        assert(f:write(string.pack(">I4", mem:read_u32(addr))))
    end
    assert(f:close())
end

local frames = 0
emu.register_frame_done(function()
    frames = frames + 1
    if wanted[frames + 2] then
        dump_region(("%s/f%04d_spr_lag2.bin"):format(dir, frames + 2), 0x600000, 0x10000)
    end
    if wanted[frames] then
        local prefix = ("%s/f%04d"):format(dir, frames)
        for _, region in ipairs(regions) do
            local name, start, size = table.unpack(region)
            dump_region(prefix .. "_" .. name .. ".bin", start, size)
        end

        local f = assert(io.open(prefix .. "_ctrl.bin", "wb"))
        for addr = 0x660000, 0x66001c, 4 do
            assert(f:write(string.pack(">I4", ctrl[addr] or 0)))
        end
        assert(f:close())

        local err = screen:snapshot(prefix .. ".png")
        if err then
            error(tostring(err))
        end
    end
    if frames >= last then
        control_tap:remove()
        machine:exit()
    end
end)
