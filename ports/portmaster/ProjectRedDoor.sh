#!/bin/bash
# PortMaster launcher for ProjectRedDoor (aarch64 handhelds: Mali/Panfrost/libmali, KMSDRM or Wayland/X11).
# Needs the firmware's libSDL2 (the arm64 build is linked against SDL2 dynamically; SDL3 has no video driver on e.g. Knulli/H700).
XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
if [ -d "/opt/system/Tools/PortMaster/" ]; then controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then controlfolder="$XDG_DATA_HOME/PortMaster"
elif [ -f "/mnt/SDCARD/App/PortMaster/control.txt" ]; then controlfolder="/mnt/SDCARD/App/PortMaster"   # spruce (TrimUI / Miyoo)
else controlfolder="/roms/ports/PortMaster"; fi
[ -f "$controlfolder/control.txt" ] && source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls 2>/dev/null

# $0, not ${BASH_SOURCE[0]}: on some firmwares (spruce) /bin/bash is busybox ash, where BASH_SOURCE is a syntax error.
GAMEDIR="$(cd "$(dirname "$0")" && pwd)/projectreddoor"
cd "$GAMEDIR" || exit 1
export XDG_DATA_HOME="$GAMEDIR/conf"
# Controller mapping, same preset as ProjectDural: PortMaster's own mapping when it provides one, otherwise the built-in
# RG34XX one (Knulli leaves $sdl_controllerconfig empty, and SDL ignores a pad it has no mapping for). The bundled
# gamecontrollerdb.txt (SDL_GameControllerDB) covers other handhelds.
[ -f "$GAMEDIR/gamecontrollerdb.txt" ] && export SDL_GAMECONTROLLERCONFIG_FILE="$GAMEDIR/gamecontrollerdb.txt"
if [ -n "$sdl_controllerconfig" ]; then
  export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
fi
if [ -z "$SDL_GAMECONTROLLERCONFIG" ]; then
  export SDL_GAMECONTROLLERCONFIG="19000000010000000100000000010000,Anbernic RG34XX Controller,platform:Linux,b:b3,a:b4,dpdown:h0.4,leftx:a0,lefty:a1,lefttrigger:b12,dpleft:h0.8,rightshoulder:b8,leftshoulder:b7,righttrigger:b13,dpright:h0.2,back:b9,start:b10,dpup:h0.1,y:b6,x:b5,guide:b11,"
fi
# Prefer the GLES2 path (libmali / Panfrost); fall back to Vulkan, then software. Override: RD_RENDERER=vulkan
export RD_RENDERER="${RD_RENDERER:-opengles2,vulkan,software}"
# Let SDL choose kmsdrm/wayland/x11 itself; export SDL_VIDEO_DRIVER=kmsdrm here only if a firmware needs it.
chmod +x ./projectreddoor
# Gamepads are read natively through SDL (no gptokeyb needed). Quit from the in-game menu (Select+Start -> Quit).
./projectreddoor --handheld "$GAMEDIR/elvactr.zip" >> "$GAMEDIR/log.txt" 2>&1
pm_finish 2>/dev/null
