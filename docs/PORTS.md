# Ports: ARM64, Mali GPUs, Vulkan

Status: **builds and the renderer selection are in place; nothing here has been run on real Mali hardware yet.**
The only arm64 target exercised so far is the GitHub `ubuntu-24.04-arm` runner (build + tests, no display). This layer
came from ReplicantGaiden, where the handheld numbers below were measured; ProjectRedDoor has not been played on a
device yet.

## How video reaches the screen

The F3 video core (`f3_video`, MAME-derived) rasterises on the **CPU** into an RGBA frame; the host uploads it as one
streaming texture and draws a single quad through SDL3's renderer. So the GPU only has to blit and scale. Any SDL3 render
driver works: `vulkan`, `opengles2`, `opengl`, `gpu` (SDL_GPU, Vulkan/Metal/D3D12 underneath) or `software`.
On a Mali device the CPU rasteriser is the cost centre, not the GPU: keep `render_scale=1` on weak cores.

## Choosing the backend

    projectreddoor --list-renderers            # video driver + compiled-in render drivers
    projectreddoor --renderer vulkan,software  # preference list, first one that initialises wins
    RD_RENDERER=opengles2 projectreddoor       # same via environment
    renderer=opengles2,vulkan                   # same in settings.ini (default: auto)

The chosen driver is printed at start-up and next to the FPS overlay. A driver the SDL build or GPU lacks is skipped.

## Handheld profile

`--handheld` = fullscreen, VSync on, renderer preference `opengles2,vulkan,software`. Typical Mali stacks:

| Stack | Video driver | Best backend |
|-------|--------------|--------------|
| libmali blob (RK3326/RK3566 handhelds), KMSDRM | `kmsdrm` | `opengles2` |
| Panfrost/Panthor Mesa (Wayland/X11/KMSDRM) | auto | `opengles2` or `vulkan` (PanVK, Valhall+) |
| Mesa Turnip, Adreno | auto | `vulkan` |

SDL picks `kmsdrm` automatically when there is no X11/Wayland; force it with `SDL_VIDEO_DRIVER=kmsdrm`.
The bundled SDL is 3.4.0 (needed for the `vulkan`/`gpu` renderers); it is built with KMSDRM/Wayland/X11/GLES/Vulkan when
the dev packages are present (the CI installs `libdrm`, `libgbm`, EGL/GL, Wayland, X11).

## PortMaster package

    cmake -S . -B build && cmake --build build            # on an aarch64 machine (or CI artifact)
    tools/package_portmaster.sh build/projectreddoor     # -> dist/ProjectRedDoor-portmaster.zip

The zip has the launcher (`ports/portmaster/ProjectRedDoor.sh`), a gptokeyb mapping and the binary; the user drops
`elvactr.zip` next to it. The launcher follows PortMaster conventions but is **unverified on devices**: expect to adjust
`control.txt` handling, controller mapping and the `gameinfo`/`port.json` metadata before submitting upstream.

## Not done

* A dedicated Vulkan presenter (own swapchain/shaders): SDL's `vulkan`/`gpu` renderers already cover blit and scaling.
* GPU-side video rasterisation (tile/line passes as shaders): big change, only worth it if the CPU rasteriser proves too slow
  on target hardware; measure first on a real device.
* Windows-on-ARM64 and Android.
