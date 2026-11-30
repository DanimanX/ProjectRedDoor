-- Dumps video state of elvactr at chosen frames for verifying our F3 video port.
-- Usage: mame elvactr ... -autoboot_script dump_video.lua   (env RD_REF_DIR, RD_FRAMES="300,700")
local dir = os.getenv("RD_REF_DIR") or "ref"
local want = {}
for f in string.gmatch(os.getenv("RD_FRAMES") or "300,700,1100,1500", "%d+") do want[tonumber(f)] = true end
local last = 0 for f in pairs(want) do if f > last then last = f end end
local mem = manager.machine.devices[":maincpu"].spaces["program"]
local vc = {}
mem:install_write_tap(0x660000, 0x66001f, "vc", function(offset, data, mask)
  local a = offset & ~3
  local old = vc[a] or 0
  vc[a] = (old & ~mask) | (data & mask)
end)
local regions = {
  {"pal", 0x440000, 0x8000}, {"spr", 0x600000, 0x10000}, {"pf", 0x610000, 0xC000},
  {"text", 0x61c000, 0x2000}, {"chr", 0x61e000, 0x2000}, {"line", 0x620000, 0x10000},
  {"pivot", 0x630000, 0x10000}, {"wram", 0x400000, 0x20000}}
local frames = 0
emu.register_frame_done(function()
  frames = frames + 1
  if want[frames] then
    for _, r in ipairs(regions) do
      local f = io.open(string.format("%s/f%04d_%s.bin", dir, frames, r[1]), "wb")
      for a = r[2], r[2] + r[3] - 1, 4 do f:write(string.pack(">I4", mem:read_u32(a))) end
      f:close()
    end
    local f = io.open(string.format("%s/f%04d_ctrl.bin", dir, frames), "wb")  -- 8 words: 0x660000..0x66001c
    for i = 0, 7 do f:write(string.pack(">I4", vc[0x660000 + i * 4] or 0)) end
    f:close()
    manager.machine.screens[":screen"]:snapshot(string.format("f%04d.png", frames))  -- into -snapshot_directory
  end
  if frames >= last then manager.machine:exit() end
end)
