# STATE.md — Turnip Driver Audit (GTA V / Adreno 750 / Winlator Bionic)
Next: COMPLETE — Import `Turnip-v27.0.0-20261124-Banners-AIO.zip` (primary) and `Turnip_v27.0.0-R3.zip` (A/B challenger) from `/sdcard/Download/turnip-candidates/` into Winlator Bionic for in-game GTA V verification.

## Target Environment (Confirmed)
- Device / GPU: Snapdragon 8 Gen 3, Adreno 750 (`FD750`, `a7xx_gen3`), Android KGSL (`/dev/kgsl-3d0` supports `IOCTL_KGSL_TIMELINE_CREATE` -> `ret=0 id=1`).
- Stack: Winlator Bionic (StevenMXZ), FEXCore `2611` (`Intermediate`), GTA V Legacy (DX11), DXVK `3.1.1-1-gplasync-arm64ec` (`Async: ON`, `Async Cache: ON`, `Max Frame Latency: OFF`), VKD3D `None`.
- DXVK timeline usage (`doitsujin/dxvk`): `VK_SEMAPHORE_TYPE_TIMELINE` in `dxvk_queue.cpp`, `dxvk_fence.cpp`, `dxvk_presenter.cpp`.
- A740 UBWC note: Mojo Launcher `tp_ubwc_flag_hint` toggle is `FD740`-only (matches StevenMXZ `0001-oneui-ubwc-hint.patch`); irrelevant to `FD750`.

## Fair Timeline Semaphore Isolation on Adreno 750 (`vk_tl_split` + `vk_tl_waitcheck`)
- Latest upstream Mesa MR 39751 (`2026-11-09`, still Draft) has zero functional timeline/submit changes vs `whitebelyash` `39751.diff` (only `kgsl_profiling` refactoring). Base single-submit GPU roundtrip is equivalent (`199.5 us` Banner AIO vs `213.0 us` sync-V32).
- **Current Mesa Emulated (Banner `AIO`, `99abc48`, post-MR 44838):** `fill256k` 200-op pipelined total `11.95–12.14 ms` (`submit=15.7–16.2 us`, `query=2.3–3.0 us`, `wait=40.4 us`, `already_signaled=0.6 us`, `poll0_200=12.3–13.6 ms`).
- **Pre-MR 44838 Emulated (`mainline-turnip-V32`, `9c7e022`):** `fill256k` total `61.92–62.15 ms` (`submit=16.1–19.6 us`, `query=285.1–290.3 us` zero-timeout stall bug, `wait=2.8–5.8 us`).
- **Native KGSL Timelines (`mainline-turnip-sync-V32`, MR 39751):** `fill256k` total `54.79–64.26 ms` (`submit=29.8–34.5 us` from 2nd `IOCTL_KGSL_GPU_AUX_COMMAND` timeline ioctl, `query=2.1 us`, `wait=241.1–281.2 us` loses pipelining, `already_signaled=1.9 us`, `poll0_200=0.66–0.91 ms`).
- **Verdict:** Post-MR-44838 emulated timelines are ~4.5–5x faster in pipelined workloads than Draft MR 39751 on this kernel; no need to downgrade Turnip or DXVK `< 2.5` for timelines.

## Final Candidate Picks (Live HMI Probe + Source Audit)
### 1. The412Banner `Banners-AIO` (`Turnip-v27.0.0-20261124-Banners-AIO.zip`) — **PRIMARY PICK**
- Live: `Mesa 27.0.0-devel (99abc48532)`, Vulkan `1.4.368`, `176` exts, `maxComputeSharedMemorySize=32768`, `subgroupSize=128`, `meshShader=0`, `heapUsage` `+16384 KB`, `img1024 mut_nolist=4194304 B`.
- Active on A750: `u_gralloc_aimapper.c`, safe `u_gralloc_fallback.c` (`numInts>=2`), process-wide `heapUsage[0]`, AHB UBWC swapchain hint (`0x10000000ull`), `dd/tu/0001`, `dd/nir/0001`; all A8xx tweaks gated off. (Banner `regular` lacks `aimapper`/UBWC/heap tracking; Banner `perf` has 0 published releases.)

### 2. StevenMXZ `v27.0.0-R3` (`Turnip_v27.0.0-R3.zip`, `v40`) — **A/B CHALLENGER**
- Live: `Mesa 27.0.0-devel (c5ef4bdfab)`, Vulkan `1.4.368`, `176` exts (identical), `32768` shared mem, `meshShader=0`, `u_gralloc_aimapper.c`, `tl_400=48.7–58.8 us/sub`.
- Unique A750 behavior: `img1024 mut_nolist=4210688 B` (proves `tu-vauzi-mutable-ubwc.patch` preserves UBWC on mutable images without format list). 89 commits behind Banner (`a21787b3`, `73334330`); swapchain UBWC hint A8xx-only. Test in-game for bandwidth gain vs artifacts.

### 3. whitebelyash `tu_v32` (`mainline-turnip-V32` / `sync-V32`) — **SKIP**
- Live: `Mesa 26.3.0-devel (9c7e022677)`, Vulkan `1.4.363`, `174` exts, `65536` shared mem (`9797598`), `14M` `.so`. Disqualified by forced `nocb` (`4a06791`), broken `is_a830` MSAA `force_sample_interp` (`6a415c5`), unsafe gralloc fallback (`6c6acf4`), cache UUID bug (`205c537`), 2-month gap in KGSL/ir3 fixes, and ~4.5–5x slower pipelined timeline submits.

## Log
- 2026-11-24: Phases 1–3 complete with phase-split timeline semaphore isolation (`vk_tl_split` / `vk_tl_waitcheck`) on Adreno 750.
