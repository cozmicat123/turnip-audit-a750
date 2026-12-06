# STATE.md — Turnip Driver Audit (Adreno 750 / Winlator Bionic & MojoLauncher)
Next: COMPLETE — Import `Turnip-v27.0.0-20261205-r4-Banners-AIO.zip` (primary) into Winlator Bionic (with `Turnip_v27.0.0-R3.zip` as GTA V A/B challenger) and MojoLauncher (`zinkPreferSystemDriver=false`, `PREF_UBWC_WORKAROUND=false`).

## Target Environment (Confirmed)
- Device / GPU: Snapdragon 8 Gen 3, Adreno 750 (`FD750`, `a7xx_gen3`), Android KGSL (`/dev/kgsl-3d0` supports `IOCTL_KGSL_TIMELINE_CREATE` -> `ret=0 id=1`).
- Winlator Stack: Winlator Bionic (StevenMXZ), FEXCore `2611` (`Intermediate`), GTA V Legacy (DX11), DXVK `3.1.1-1-gplasync-arm64ec` (`Async: ON`, `Async Cache: ON`, `Max Frame Latency: OFF`), VKD3D `None`.
- A740 UBWC note: `tp_ubwc_flag_hint` toggle is `FD740`-only (`8g2_oneui.py` / `0001-oneui-ubwc-hint.patch`); keep OFF on `FD750`.

## Fair Timeline Semaphore Isolation on Adreno 750 (`vk_tl_split` + `vk_tl_waitcheck`)
- Upstream Mesa MR 39751 (`2026-11-25`, `630bef3ce`, still Draft): refactored `kgsl_timeline_wait_ioctl` (`timeout_ms`) and timeline submit helpers, still submits extra `KGSL_GPU_AUX_COMMAND_TIMELINE` aux ioctl; not merged.
- **Latest Mesa Emulated (Banner `20261205-r4-AIO`, `aef7195d4f`, post-`1eda9623`):** `fill256k` 200-op `11.93 ms` (`submit=14.0 us`, `query=2.2 us`, `wait=42.4 us`), `empty_cb=10.11 ms` (`submit=10.9 us`), `roundtrip=193.8 us`, `fence_400=19.83 ms (49.6 us/sub)`, `tl_400=21.83 ms (54.6 us/sub)`, `poll0_200=12.97 ms`.
- **MojoLauncher Built-in (`Mesa 26.3.1`, `977d606575`):** has `MR 44838` fix (`query=2.1 us`), `fill256k=12.34 ms` (`submit=19.4 us`), `empty_cb=12.63 ms` (`submit=16.6 us`), `roundtrip=237.1 us`, `fence_400=24.61 ms (61.5 us/sub)`, `tl_400=24.49 ms (61.2 us/sub)`.
- **Pre-MR 44838 Emulated (`whitebelyash tu_v32`, `9c7e022`):** `fill256k=61.92–62.15 ms` (`query=285.1–290.3 us` zero-timeout stall bug).
- **Native KGSL Timelines (`sync-V32`, MR 39751):** `fill256k=54.79–64.26 ms` (`submit=29.8–34.5 us`, `wait=241.1–281.2 us`).

## Final Candidate Picks (Live HMI Probe + Source Audit, 2026-12-07)
### 1. The412Banner `Banners-AIO` (`Turnip-v27.0.0-20261205-r4-Banners-AIO.zip`, `85e29f9`) — **PRIMARY PICK (Winlator + MojoLauncher)**
- Live: `Mesa 27.0.0-devel (git-aef7195d4f)`, Vulkan `1.4.368`, `177` exts (`+VK_EXT_pipeline_robustness` via `c8135a28`), `maxComputeSharedMemorySize=32768`, `subgroupSize=128`, `meshShader=0`, `heapUsage` `+16384 KB` (upstream `a5b7ecdf`), `img1024 mut_nolist=4194304 B`, `8.3M` `.so`.
- Key A750 wins vs Nov 24 (`99abc48532`): pointer-based `tu_program_state` bind avoiding ~9 KB copy (`2cf3bd78`), A750 `ir3` descriptor prefetch caps (`fs=16`/`non_fs=16`/`binning_vs=32`, `8d91b023`), UBWC macrotile CS alignment & non-Z-first 3D writes (`be1c9063`, `38c71656`), occlusion query sync (`98d11362`, `62c89fff`), empty-FS dynamic offset fix (`5de9701e`), `ir3` legalize/RA/sched/imul-fusion fixes (`a4a7807c`, `7e40a350`, `9e285a37`, `4381ad6f`..`905c8390`).
- Active AIO-only on A750 (vs `Standard` `20261205-r4`, `tl_400=24.15 ms`, clean WSI fallback): `u_gralloc_aimapper.c`, safe `u_gralloc_fallback.c` (`numInts>=2`), AHB UBWC swapchain hint (`0x10000000ull`), `dd/tu/0001`, `dd/nir/0001`; all A8xx tweaks gated off.

### 2. StevenMXZ `v27.0.0-R3` (`Turnip_v27.0.0-R3.zip`, `v40`) — **WINLATOR A/B CHALLENGER**
- Status: No new Turnip release since `2026-11-23` (repo `e0d2d90` changes are A6xx D32S8, A8xx rebases, dropping `process_heap_usage.py`). Live: `Mesa 27.0.0-devel (c5ef4bdfab)`, `176` exts, `img1024 mut_nolist=4210688 B` (`tu-vauzi-mutable-ubwc.patch`). Keep only for GTA V UBWC A/B test.

### 3. whitebelyash `tu_v32` (`258fc21`) — **SKIP**
- Unchanged (`Mesa 26.3.0-devel`, `9c7e022677`, `174` exts). Disqualified by forced `nocb`, broken `is_a830` MSAA `force_sample_interp`, unsafe gralloc fallback, cache UUID bug, 2+ month gap, and pre-MR 44838 stall.

## MojoLauncher Audit (`MojoLauncher @ a75d895`, `mojoexec @ 52e770a`, `MojoLauncher-release (2).apk`)
- **Custom Turnip overrides BOTH native Vulkan & Zink:** `GameActivity.java:129-130` calls `overrideVulkanDriver()` when `!PREF_ZINK_PREFER_SYSTEM_DRIVER`. Native Vulkan uses `lwjgl_dlopen_hook.c:30-33` -> `mojoexec_acq_vulkan_handle()` -> `libmjlvlk.so`. Zink calls `MojoExec.preloadVulkan()` (`MesaRenderSpec.java:69,156`), and `strings libgallium_dri.so` confirms Zink loads `libmjlvlk.so`.
- **Built-in Turnip (`libvulkan_freedreno.so`, `14M`):** `Mesa 26.3.1 (git-977d606575)` from `MojoLauncher/mesa-unified2` `mojo/26.3` (`77bcd5d`), `apiVersion=1.4.363`, `159` exts (**18 fewer** than Dec 5 Banners-AIO, missing `VK_KHR_dynamic_rendering_local_read`, `maintenance5/6/7`, `map_memory2`, `line_rasterization`, `index_type_uint8`, `vertex_attribute_divisor`, `shader_float_controls2`, `shader_subgroup_rotate`, `shader_quad_control`, `shader_maximal_reconvergence`, `EXT_pipeline_robustness`), `maxComputeSharedMemorySize=65536`, and 11–25% slower submit/roundtrip vs Dec 5 Banners-AIO.
- **Freedreno (`freedreno_kgsl`) vs Zink (`vulkan_zink`):** Both run from bundled `libgallium_dri.so` (`Mesa 26.3.1`). `freedreno_kgsl` sets `MESA_LOADER_DRIVER_OVERRIDE=kgsl` (native Gallium GL on KGSL, zero Vulkan translation, ignores custom Turnip `.zip`). `vulkan_zink` forces GL `4.6`/GLSL `460` and uses your custom Turnip `27.0.0-devel` (`aef7195d4f`, incl. `c99d3b50` Zink query fix). Use `Banners-AIO` for MC Vulkan `26.2–26.4` and Zink; test `freedreno_kgsl` vs `vulkan_zink`+`Banners-AIO` in-game for older OpenGL versions.

## Log
- 2026-11-24: Phases 1–3 complete with phase-split timeline semaphore isolation on Adreno 750.
- 2026-12-07: Re-audited builders, upstream Mesa `tu`/`ir3`, MR 39751; promoted `Banners-AIO v27.0.0-20261205-r4` (`aef7195d4f`); audited `MojoLauncher` (`a75d895`), `mojoexec` (`52e770a`), and built-in `Mesa 26.3.1` (`977d606575`) on Adreno 750.
