# STATE.md — Turnip Driver Audit (Adreno 750 / Winlator Bionic & MojoLauncher)
Next: COMPLETE — `Turnip-v27.0.0-20261215-r2-Banners-AIO.zip` (`3ce7068f30`) is the uncontested primary pick for Winlator Bionic (GTA V / DXVK) and MojoLauncher (MC Vulkan & Zink; `zinkPreferSystemDriver=false`, `PREF_UBWC_WORKAROUND=false`). Run `./check_updates.sh 2026-12-16` for future checks.

## Target Environment (Confirmed)
- Device / GPU: Snapdragon 8 Gen 3, Adreno 750 (`FD750`, `a7xx_gen3`), Android KGSL (`/dev/kgsl-3d0` `IOCTL_KGSL_TIMELINE_CREATE` -> `ret=0 id=1`).
- Winlator Stack: Winlator Bionic (StevenMXZ), FEXCore `2611` (`Intermediate`), GTA V Legacy (DX11), DXVK `3.1.1-1-gplasync-arm64ec` (`Async: ON`, `Async Cache: ON`, `Max Frame Latency: OFF`), VKD3D `None`.
- A740 UBWC note: `tp_ubwc_flag_hint` toggle is `FD740`-only (`8g2_oneui.py` / `0001-oneui-ubwc-hint.patch`); keep OFF on `FD750`.

## Headless Adreno 750 Verification & Microbenchmarks (Warmed Up, 2026-12-16)
- **DXVK D3D11 Mutable-Image UBWC (`doitsujin/dxvk` + `vk_dxvk_ubwc_test`):** DXVK passes `VkImageFormatListCreateInfo` for non-planar mutable color textures (`d3d11_texture.cpp:89-93`, `dxvk_image.cpp:288-309`). `DEC15_AIO`, `DEC15_STD`, `STEVEN_R4`, `STEVEN_R4P` all enable UBWC on all 6 DXVK families (`4210688 B` / `8421376 B`, `0/0` aliasing errors, `vk_ubwc_bench` `immut=13.05–13.83 ms`).
- **Graphics Pipeline Bind CPU (`vk_a750_suite`, `20k` binds):** `DEC15_AIO=3.65 ms (183 ns/bind)`, `STEVEN_R4P=3.69 ms`, `STEVEN_R4=3.73 ms`, `DEC15_STD=4.60 ms` vs `PURPLE_T31=7.39 ms`, `PURPLE_T31V1=8.23 ms`, `PURPLE_T31V2=8.27 ms` (**2.0x–2.26x slower** on MrPurple; `MOJO_2631=8.34 ms`).
- **CS 2D-Array Write (`256x256x32`, 40 dispatches):** `DEC15_AIO=14.75 ms` vs `DEC15_STD=18.14 ms` vs `STEVEN_R4/R4P=21.22–21.28 ms` vs `PURPLE_T31x=24.49–29.06 ms`.
- **Timeline / Submit (`vk_tl_split` + `vk_tl_bench`):** `DEC15_AIO` `empty_cb=5.17 ms`, `fill256k=5.49 ms`, `tl_400=10.74 ms (26.8 us/sub)`; `STEVEN_R4P` `5.58 / 5.84 / 8.90 ms`; `DEC15_STD` `5.79 / 5.03 / 9.50 ms`; `PURPLE_T31/T31V1` `8.78–10.14 / 10.20–11.59 / 9.07 ms`.

## Final Candidate Picks (2026-12-16)
### 1. The412Banner `Banners-AIO` (`Turnip-v27.0.0-20261215-r2-Banners-AIO.zip`, `0777331`) — **UNCONTESTED PRIMARY**
- Live: `Mesa 27.0.0-devel (git-3ce7068f30)`, Vulkan `1.4.370`, `177` exts, `maxComputeSharedMemorySize=32768`, `meshShader=0`, upstream `heapUsage`, `8.58M` `.so`.
- New since `20261205-r4`: upstream `f657bc38` (lower buffer copy alignment), `c3e169fe`, `b6d490ea`, GMEM autotune occlusion queries (`a51bb292`/`a788d2fe`/`0dd04efa`), `b3068ad7`; plus AIO `1abc5c7` (DD-Turnip v1.6.0): `tu/0002` (serialized retained LTO NIR), `tu/0003` (release oversized CS BOs on reset), `tu/0004` (hardware slot layout mapping), `tu/0006` (`tu_expose_device_local_only_memory_type=true` for native Vulkan), `tu/0007-0008` (`VK_EXT_descriptor_heap` behind `TU_EXPERIMENTAL`), keeping `AIMapper` + safe gralloc + AHB UBWC swapchain hint. (`Standard` `20261215-r2` is clean WSI fallback.)

### 2. StevenMXZ `v27.0.0-R4` / `R4-patch` (`1d4a3f2`) — **RUNNER-UP / SUPERSEDED**
- `STEVEN_R4` (`da3f9ea9b1`, `1.4.370`, `8.62M`): caught up to `2cf3bd78` (`3.73 ms` bind), has `AIMapper` + `tu-vauzi-mutable-ubwc.patch` (`mut_nolist=13.01 ms`, redundant for DXVK), lacks DD v1.6.0 (`0002`–`0006`).
- `STEVEN_R4P` (`dbfb907dbf`): adds `0002-mr45752-a7xx-gen1-fixes.patch` and `0003-re-engine-a6xx-a7xx-gen1.patch` (both `a7xx_gen1`-only; zero A750 benefit) and drops `vauzi`.

### 3. MrPurple666 `purple-turnip` (`T31v2` / `T31` / `T31v1`) — **SKIP / DISQUALIFIED**
- Closed-source (`PurpleVK 27.0.0-devel (git-4679de8e41)`, HTTP 404 on upstream Mesa; `freedreno-CI` stale since `2023-06-09`), Vulkan `1.4.368`, `176` exts, no `AIMapper`, bloated `10.7–12.9M` `.so`, non-upstream `maxComputeSharedMemorySize=65536` on A750, 2.0x–2.26x slower pipeline binds (`7.39–8.27 ms`).
- **Critical `T31v2` defect:** hard-disables UBWC globally on all images (`img1024 base=4194304`, all 6 DXVK formats `4194304`/`8388608` even with `TU_DEBUG=""`), causing a **4.1x copy/blit bandwidth regression** (`53.92/53.99 ms` vs `13.05–13.83 ms`).

### 4. whitebelyash `tu_v32` (`258fc21`) — **SKIP**
- Unchanged (`Mesa 26.3.0-devel`, `9c7e022677`, `174` exts); disqualified (`nocb`, broken `is_a830` MSAA, unsafe gralloc fallback, cache UUID bug, pre-MR 44838 stall).

## MojoLauncher Audit (`MojoLauncher @ a75d895`, `mojoexec @ 52e770a`)
- Custom Turnip overrides BOTH native Vulkan & Zink (`libmjlvlk.so`); built-in Turnip (`Mesa 26.3.1`, `159` exts) is 2.28x slower in `vkCmdBindPipeline` than `DEC15_AIO`. `freedreno_kgsl` is native Gallium GL on KGSL (ignores custom Turnip).

## Open Upstream Mesa MRs to Watch (`gitlab.freedesktop.org/mesa/mesa`)
- `!46400` (`VK_KHR_pipeline_binary`), `!46556` (`ir3` early preamble), `!47105` (`ir3: getting mad'er`), `!39751` (`[DRAFT] tu/kgsl: timeline-based queue and sync primitives`).

## Native Vulkan GTA V Android (`com.thegwchr.fuzzy`) Audit (2026-12-16)
- **Architecture:** Native ARM64 RAGE + Vulkan 1.3 + pre-compiled SPIR-V (`android_spv_final`, ASTC asset pack; optional `-usePCAssets` for BCn). No DXVK/Wine.
- **In-Game Winner (`reports/fuzzy_ingame_bench_20261216.md`, supersedes synthetic `vk_fuzzy_bench_v2`):** On real RAGE pipelines (`1584x720`, `PIN THREADS TO CORES: ON`, warm `24 MB` cache), `Turnip-v27.0.0-20261215-r2-Banners-AIO` (`3ce7068f30`) beat YAAP `SYSTEM` (`1.3.128`, `E031.45.02.26`) by **`+13.9%` overall (`58.9` vs `51.7 fps`)**, **`+24.8%` in Pass 3 (`57.9` vs `46.4 fps`)**, and `-5 to -13 ms` on 99th-percentile frame times (`24-28 ms` vs `29-40 ms`) with no noticeable heat. `1900x864` on `Banners-AIO` averaged `55.4 fps` (`Pass 3: 51.0 fps`, heat noticed).
- **Synthetic A750 Scaling (`reports/fuzzy_v2_bench_20261216.txt`, `reports/fuzzy_abca_20261216.txt`):** `2112x960` is the GPU efficiency knee (`+16%` over `1900x864` vs `+25-30%` cliff to `2376x1080`); ASTC + AF scales `2.5x` at `16x` (cap at `4x`/`8x`); `SHADOW_TAPS` scales `7.1-8.1x` (`SOFT SHADOWS: LOW`); `OVERDRAW` scales `8.2x`. Synthetic 2-pipeline `24p/3sub` favored `SYSTEM` by ~5%, but real in-game shader/state complexity flipped decisively to `Banners-AIO`.
- **Final Presets (`Banners-AIO`, `PIN THREADS TO CORES: ON`, YAAP `Balanced`):**
  - **FPS (60 FPS default):** `1584x720`, `V-SYNC: ON`, `TARGET FPS: 60`, `DRAW DISTANCE: x0.8`, `SHADOWS: HIGH`, `SOFT SHADOWS: LOW`, `REFLECTIONS: HIGH`, `AO: LOW`, `FXAA: ON`, `GRASS: NORMAL`, `PARTICLES: HIGH`, `WATER: ON`, `POST FX: NORMAL`, `MOTION BLUR: OFF`, `FOG VOLUMES: OFF`, `AF: 4x`, `TEXTURES: VERY HIGH`.
  - **Fidelity (30 FPS cinematic):** Same base with `2112x960`, `TARGET FPS: 30`, `GRASS: HIGH`, `POST FX: HIGH`, `FOG VOLUMES: ON`, `MOTION BLUR: ON` (optional), `AF: 8x`.
## Log
- 2026-11-24: Phases 1–3 complete with timeline semaphore isolation on Adreno 750.
- 2026-12-07: Promoted `Banners-AIO v27.0.0-20261205-r4` (`aef7195d4f`); audited MojoLauncher + DXVK UBWC format lists.
- 2026-12-16: Promoted `Banners-AIO v27.0.0-20261215-r2` (`3ce7068f30` + DD v1.6.0); audited `StevenMXZ R4`/`R4-patch` and closed-source `MrPurple666 T31`/`T31v1`/`T31v2` (disqualified: `T31v2` hard-disables UBWC, 4.1x bandwidth loss; all `T31x` 2x+ slower binds).
- 2026-12-16: Benchmarked native Vulkan `SYSTEM` vs `DEC15_AIO`/`DEC15_STD`/`STEVEN_R4` (`vk_fuzzy_bench_v2`, A-B-C-A clock-parity) for `com.thegwchr.fuzzy`.
