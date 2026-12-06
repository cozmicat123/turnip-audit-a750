# STATE.md — Turnip Driver Audit (Adreno 750 / Winlator Bionic & MojoLauncher)
Next: COMPLETE — Use `Turnip-v27.0.0-20261205-r4-Banners-AIO.zip` as primary for Winlator Bionic and MojoLauncher (`zinkPreferSystemDriver=false`, `PREF_UBWC_WORKAROUND=false`). Run `./check_updates.sh <YYYY-MM-DD>` for future upstream/builder checks.

## Target Environment (Confirmed)
- Device / GPU: Snapdragon 8 Gen 3, Adreno 750 (`FD750`, `a7xx_gen3`), Android KGSL (`/dev/kgsl-3d0` supports `IOCTL_KGSL_TIMELINE_CREATE` -> `ret=0 id=1`).
- Winlator Stack: Winlator Bionic (StevenMXZ), FEXCore `2611` (`Intermediate`), GTA V Legacy (DX11), DXVK `3.1.1-1-gplasync-arm64ec` (`Async: ON`, `Async Cache: ON`, `Max Frame Latency: OFF`), VKD3D `None`.
- A740 UBWC note: `tp_ubwc_flag_hint` toggle is `FD740`-only (`8g2_oneui.py` / `0001-oneui-ubwc-hint.patch`); keep OFF on `FD750`.

## Headless Adreno 750 Microbenchmarks (Warmed Up, 2026-12-07)
- **Timeline / Submit (`vk_tl_split` + `vk_tl_waitcheck` + `vk_tl_bench`):**
  - `DEC5_AIO` (`aef7195d4f`, post-`1eda9623`): `fill256k=11.93 ms` (`submit=14.0 us`, `query=2.2 us`), `empty_cb=10.11 ms`, `roundtrip=193.8 us`, `fence_400=19.83 ms`, `tl_400=21.83 ms (54.6 us/sub)`.
  - `MOJO_2631` (`977d606575`): has `MR 44838` fix (`query=2.1 us`), `fill256k=12.34 ms` (`submit=19.4 us`), `empty_cb=12.63 ms`, `roundtrip=237.1 us`, `fence_400=24.61 ms`, `tl_400=24.49 ms (61.2 us/sub)`.
  - `whitebelyash tu_v32` (`9c7e022`, pre-MR 44838) / `sync-V32` (Draft MR 39751, `630bef3ce` still Draft `2026-11-25`): `fill256k=61.92–62.15 ms` / `54.79–64.26 ms` (~4.5–5x slower).
- **Graphics Pipeline Bind CPU (`vk_a750_suite`, `20k` binds, upstream `2cf3bd78`):** `DEC5_AIO=4.41 ms (220 ns/bind)` vs `DEC5_STD=5.17 ms (258 ns/bind)` vs `STEVEN_R3=7.73 ms (387 ns/bind)` vs `MOJO_2631=8.34 ms (417 ns/bind)` (**1.76x–1.89x faster** on `DEC5_AIO`).
- **UBWC Bandwidth (`vk_ubwc_bench`, `2048x2048` RGBA8, 80 ops):**
  - Immutable (`16842752 B`): `DEC5_AIO=14.80/15.18 ms`, `STEVEN_R3=14.75/15.57 ms`, `MOJO_2631=16.47/16.80 ms` (copy/blit).
  - Mutable no-format-list: `STEVEN_R3` (`16842752 B`, `tu-vauzi-mutable-ubwc.patch`) **`17.06/16.72 ms`** vs `DEC5_AIO` (`16777216 B`) `53.99/54.40 ms` and `MOJO_2631` `55.28/54.10 ms` (**3.16x–3.25x faster** on `R3`).
- **Mutable-UBWC Aliasing (`vk_mut_ubwc_verify`, 16x16 compressible tiles):** `0/65536` errors on `RGBA8`, `BGRA8`, `R32U`, `R16G16U` for both `DEC5_AIO` and `STEVEN_R3` (sRGB/RT aliasing untested).
- **CS 2D-Array Write (`vk_a750_suite`, `256x256x32`, 40 dispatches):** Warmed up ~equal across all (`20.90–21.54 ms`).
- **Headless Mojo EGL (`egl_headless_bench`):** `eglInitialize` fails under `EGL_PLATFORM_SURFACELESS_MESA` on both `kgsl` and `zink`; Freedreno vs Zink requires in-app testing.

## Final Candidate Picks (2026-12-07)
### 1. The412Banner `Banners-AIO` (`Turnip-v27.0.0-20261205-r4-Banners-AIO.zip`, `85e29f9`) — **PRIMARY PICK**
- Live: `Mesa 27.0.0-devel (git-aef7195d4f)`, Vulkan `1.4.368`, `177` exts (`+VK_EXT_pipeline_robustness`), `maxComputeSharedMemorySize=32768`, `meshShader=0`, upstream `heapUsage` (`a5b7ecdf`), `8.3M` `.so`.
- Key A750 wins: `2cf3bd78` (1.76x faster `vkCmdBindPipeline`), `8d91b023` (A750 `ir3` prefetch caps), `be1c9063`/`38c71656`, `98d11362`/`62c89fff`, `5de9701e`, `c99d3b50` (Zink), `a4a7807c`/`7e40a350`/`9e285a37`; AIO-only `u_gralloc_aimapper.c`, safe `u_gralloc_fallback.c`, AHB UBWC swapchain hint, `dd/tu/0001`, `dd/nir/0001`. (`Standard` `20261205-r4` is clean WSI fallback.)

### 2. StevenMXZ `v27.0.0-R3` (`Turnip_v27.0.0-R3.zip`, `v40`) — **A/B CHALLENGER**
- No new Turnip release since `2026-11-23` (`c5ef4bdfab`, `176` exts). Proven ~3.2x faster on `MUTABLE_FORMAT_BIT` no-list copies/blits (`tu-vauzi-mutable-ubwc.patch`) with `0/65536` sampled alias errors, but 1.76x slower `vkCmdBindPipeline` and ~12 days behind upstream.

### 3. whitebelyash `tu_v32` (`258fc21`) — **SKIP**
- Unchanged (`Mesa 26.3.0-devel`, `9c7e022677`, `174` exts). Disqualified (`nocb`, broken `is_a830` MSAA, unsafe gralloc fallback, cache UUID bug, pre-MR 44838 stall).

## MojoLauncher Audit (`MojoLauncher @ a75d895`, `mojoexec @ 52e770a`, `MojoLauncher-release (2).apk`)
- **Custom Turnip overrides BOTH native Vulkan & Zink:** `lwjgl_dlopen_hook.c:30-33` -> `mojoexec_acq_vulkan_handle()` -> `libmjlvlk.so`; Zink calls `MojoExec.preloadVulkan()` (`MesaRenderSpec.java:69,156`) and `libgallium_dri.so` references `libmjlvlk.so`.
- **Built-in Turnip (`14M`):** `Mesa 26.3.1 (git-977d606575)` (`mojo/26.3`), `159` exts (**18 fewer** than `DEC5_AIO`), 1.89x slower `vkCmdBindPipeline`, ~11–25% slower submit/roundtrip.
- **Freedreno (`freedreno_kgsl`) vs Zink (`vulkan_zink`):** Both run from bundled `Mesa 26.3.1` `libgallium_dri.so`; `freedreno_kgsl` is native Gallium GL on KGSL (ignores custom Turnip), `vulkan_zink` routes through custom `DEC5_AIO`.

## Log
- 2026-11-24: Phases 1–3 complete with timeline semaphore isolation on Adreno 750.
- 2026-12-07: Promoted `Banners-AIO v27.0.0-20261205-r4` (`aef7195d4f`); audited MojoLauncher (`a75d895` / `52e770a` / built-in `26.3.1`); ran headless A750 UBWC, mutable-aliasing, CS-array, and `vkCmdBindPipeline` benchmarks; added `check_updates.sh`.
