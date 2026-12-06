# STATE.md — Turnip Driver Audit (GTA V / Adreno 750 / Winlator Bionic)
Next: COMPLETE — Import `Turnip-v27.0.0-20261205-r4-Banners-AIO.zip` (primary, upgraded from 20261124) and `Turnip_v27.0.0-R3.zip` (A/B challenger) from `/sdcard/Download/turnip-candidates/` into Winlator Bionic for in-game GTA V verification.

## Target Environment (Confirmed)
- Device / GPU: Snapdragon 8 Gen 3, Adreno 750 (`FD750`, `a7xx_gen3`), Android KGSL (`/dev/kgsl-3d0` supports `IOCTL_KGSL_TIMELINE_CREATE` -> `ret=0 id=1`).
- Stack: Winlator Bionic (StevenMXZ), FEXCore `2611` (`Intermediate`), GTA V Legacy (DX11), DXVK `3.1.1-1-gplasync-arm64ec` (`Async: ON`, `Async Cache: ON`, `Max Frame Latency: OFF`), VKD3D `None`.
- DXVK timeline usage (`doitsujin/dxvk`): `VK_SEMAPHORE_TYPE_TIMELINE` in `dxvk_queue.cpp`, `dxvk_fence.cpp`, `dxvk_presenter.cpp`.
- A740 UBWC note: `tp_ubwc_flag_hint` toggle is `FD740`-only (`8g2_oneui.py` / `0001-oneui-ubwc-hint.patch`); irrelevant to `FD750`.

## Fair Timeline Semaphore Isolation on Adreno 750 (`vk_tl_split` + `vk_tl_waitcheck`)
- Upstream Mesa MR 39751 (`2026-11-25`, `630bef3ce`, still Draft): refactored `kgsl_timeline_wait_ioctl` (`timeout_ms`) and timeline submit helpers, still submits extra `KGSL_GPU_AUX_COMMAND_TIMELINE` aux ioctl; not merged.
- **Latest Mesa Emulated (Banner `20261205-r4-AIO`, `aef7195d4f`, post-`1eda9623` `u_cnd_monotonic`):** `fill256k` 200-op total `11.93 ms` (`submit=14.0 us`, `query=2.2 us`, `wait=42.4 us`), `empty_cb=10.11 ms`, `roundtrip=193.8 us`, `already_signaled=0.6 us`, `fence_400=19.83 ms (49.6 us/sub)`, `tl_400=21.83 ms (54.6 us/sub)`, `poll0_200=12.97 ms`. (Nov 24 `AIO` `99abc48`: `fill256k=11.95–12.14 ms`, `roundtrip=199.5 us`.)
- **Pre-MR 44838 Emulated (`mainline-turnip-V32`, `9c7e022`):** `fill256k` total `61.92–62.15 ms` (`query=285.1–290.3 us` zero-timeout stall bug).
- **Native KGSL Timelines (`mainline-turnip-sync-V32`, MR 39751):** `fill256k` total `54.79–64.26 ms` (`submit=29.8–34.5 us`, `wait=241.1–281.2 us`).
- **Verdict:** Post-MR-44838 emulated timelines remain ~4.5–5x faster in pipelined workloads than Draft MR 39751 on this kernel; zero regression in Dec 5 `u_cnd_monotonic` build.

## Final Candidate Picks (Live HMI Probe + Source Audit, 2026-12-07)
### 1. The412Banner `Banners-AIO` (`Turnip-v27.0.0-20261205-r4-Banners-AIO.zip`, `85e29f9`) — **PRIMARY PICK**
- Live: `Mesa 27.0.0-devel (git-aef7195d4f)`, Vulkan `1.4.368`, `177` exts (`+VK_EXT_pipeline_robustness` via `c8135a28`), `maxComputeSharedMemorySize=32768`, `subgroupSize=128`, `meshShader=0`, `heapUsage` `+16384 KB` (now upstream via `a5b7ecdf`), `img1024 mut_nolist=4194304 B`, `8.3M` `.so`.
- New A750-relevant upstream wins vs Nov 24 (`99abc48532`): pointer-based `tu_program_state` bind avoiding ~9 KB copy (`2cf3bd78`), A750-tuned `ir3` descriptor prefetch limits (`fs=16`/`non_fs=16`/`binning_vs=32`, `8d91b023`), UBWC macrotile CS alignment & non-Z-first 3D writes (`be1c9063`, `38c71656`), occlusion query sync fixes (`98d11362`, `62c89fff`), empty-FS dynamic offset fix (`5de9701e`), `ir3` legalize/RA/sched/imul-fusion fixes (`a4a7807c`, `7e40a350`, `9e285a37`, `4381ad6f`..`905c8390`). (`c6032750` `QCTDD11168486` is `a7xx_gen2`; `mr46926_d32s8_narrow.py` is A6xx-only.)
- Active AIO-only on A750 (vs `Standard` `20261205-r4` which now shares native `heapUsage` + `177` exts, `tl_400=24.15 ms`): `u_gralloc_aimapper.c`, safe `u_gralloc_fallback.c` (`numInts>=2`), AHB UBWC swapchain hint (`0x10000000ull`), `dd/tu/0001`, `dd/nir/0001`; all A8xx tweaks gated off.

### 2. StevenMXZ `v27.0.0-R3` (`Turnip_v27.0.0-R3.zip`, `v40`) — **A/B CHALLENGER**
- Status (2026-12-07): No new Turnip release since `2026-11-23` (Nov 24 releases `v891.17`/`v886.6` are proprietary blobs; repo `e0d2d90` changes are A6xx D32S8, A8xx recovery/Gen8/mesh rebases, and dropping `process_heap_usage.py`).
- Live: `Mesa 27.0.0-devel (c5ef4bdfab)`, Vulkan `1.4.368`, `176` exts, `32768` shared mem, `meshShader=0`, `u_gralloc_aimapper.c`, `tl_400=48.7–58.8 us/sub`.
- Unique A750 behavior: `img1024 mut_nolist=4210688 B` (`tu-vauzi-mutable-ubwc.patch` preserves UBWC on mutable images without format list). Now ~12 days of upstream `tu`/`ir3` commits behind Banner `20261205-r4`; keep strictly for in-game UBWC bandwidth vs artifacts A/B test.

### 3. whitebelyash `tu_v32` (`mainline-turnip-V32` / `sync-V32`, `258fc21`) — **SKIP**
- Status (2026-12-07): Unchanged at `tu_v32` (`Mesa 26.3.0-devel`, `9c7e022677`, `174` exts, `65536` shared mem). Disqualified by forced `nocb` (`4a06791`), broken `is_a830` MSAA `force_sample_interp` (`6a415c5`), unsafe gralloc fallback (`6c6acf4`), cache UUID bug (`205c537`), 2+ month upstream gap, and ~4.5–5x slower pipelined timeline submits.

## Log
- 2026-11-24: Phases 1–3 complete with phase-split timeline semaphore isolation (`vk_tl_split` / `vk_tl_waitcheck`) on Adreno 750.
- 2026-12-07: Re-audited all 3 builder repos, upstream Mesa `tu`/`ir3` (`2026-11-24..2026-12-05`), and MR 39751; live HMI-probed and benchmarked `Turnip-v27.0.0-20261205-r4-Banners-AIO` (`aef7195d4f`) and `Standard` on Adreno 750; promoted `20261205-r4-Banners-AIO` to primary pick.
