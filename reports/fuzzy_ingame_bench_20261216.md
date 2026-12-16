# GTA V Native Android (`com.thegwchr.fuzzy`) In-Game Audit — OnePlus 12 (2026-12-16)

- **Device / OS:** OnePlus 12 (`CPH2573`, `waffle`, Snapdragon 8 Gen 3 / Adreno 750, 16 GB RAM), YAAP Vanilla Android 17 (unrooted)
- **Drivers Tested:** YAAP `SYSTEM` Qualcomm Vulkan (`1.3.128`, compiler `E031.45.02.26`) vs. `Turnip-v27.0.0-20261215-r2-Banners-AIO` (`1.4.370`, `3ce7068f30`)
- **Base Graphics Settings (all runs):** `CUSTOM`, `V-SYNC: ON`, `TARGET FPS: 60`, `DRAW DISTANCE: x0.8`, `SHADOW QUALITY: HIGH`, `SOFT SHADOWS: LOW`, `HIGH RES SHADOWS: OFF`, `EXTENDED SHADOW DISTANCE: x1`, `REFLECTION QUALITY: HIGH`, `AMBIENT OCCLUSION: LOW`, `FXAA: ON`, `GRASS QUALITY: NORMAL`, `PARTICLES QUALITY: HIGH`, `WATER QUALITY: ON`, `POST FX: NORMAL`, `MOTION BLUR: OFF`, `FOG VOLUMES: OFF`, `ANISOTROPIC FILTERING: 4x`, `TEXTURE QUALITY: VERY HIGH`

## In-Game `Benchmark Runs` Matrix

| Time | Driver | Resolution | Pin Cores | KProfiles | Cache | Avg FPS | Pass 1 | Pass 2 | Pass 3 | Pass 4 | Pass 5 | 99% Frame Time | Thermal Note |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 10:59 | `SYSTEM` | `2112x960` | OFF | Battery | Cold (24.0 MB) | `42.8` | `43.5` (min 10.3) | `41.5` | `39.3` | `44.2` | `45.5` | `34-46 ms` | — |
| 11:06 | `SYSTEM` | `2112x960` | ON | Battery | Warm (24.1 MB) | `43.4` | `42.3` (min 9.9) | `42.1` | `39.8` | `45.4` | `47.4` | `34-40 ms` | — |
| 11:12 | `SYSTEM` | `2112x960` | ON | Balanced | Warm (24.1 MB) | `43.2` | `42.4` (min 9.4) | `42.3` | `38.6` | `45.5` | `47.2` | `33-42 ms` | Slight back-to-back heat soak |
| 11:27 | `SYSTEM` | `1584x720` | ON | Balanced | Warm (24.1 MB) | `51.7` | `49.5` (min 11.4) | `51.6` | `46.4` | `54.3` | `56.6` | `29-40 ms` | No noticeable heat |
| 11:34 | `Banners-AIO` | `1584x720` | ON | Balanced | Cold (23.9 MB) | `58.6` | `57.0` (min 7.5) | `60.3` | `57.1` | `59.3` | `59.4` | `24-30 ms` | — |
| 11:41 | `Banners-AIO` | `1584x720` | ON | Balanced | Warm (24.0 MB) | **`58.9`** | `58.2` (min 10.6) | `59.9` | **`57.9`** | `59.2` | `59.3` | **`24-28 ms`** | No noticeable heat; riding 60 cap |
| 11:47 | `Banners-AIO` | `1900x864` | ON | Balanced | Warm (24.0 MB) | `55.4` | `56.0` (min 8.4) | `57.3` | `51.0` | `57.4` | `55.3` | `27-30 ms` | Heat noticed |

## Key Findings
- **In-game driver winner (`Banners-AIO` over `SYSTEM`):** Reversed the 2-pipeline synthetic `vk_fuzzy_bench_v2` result. At `1584x720` (warm cache), `Banners-AIO` beat `SYSTEM` by **`+7.2 fps` (`+13.9%`) overall** (`58.9` vs `51.7 fps`), **`+11.5 fps` (`+24.8%`) in Pass 3** (`57.9` vs `46.4 fps`), and cut `5-13 ms` off 99th-percentile frame times across all 5 passes.
- **Mixed-bound scaling (`960p -> 720p` on `SYSTEM`):** Cutting pixels by `43.8%` reduced frame time by `16.5%` (`23.15 -> 19.34 ms`), splitting the `720p` frame into `~14.4 ms` resolution-independent overhead and `~4.9 ms` display-resolution GPU fillrate.
- **Core pinning & KProfiles:** `PIN THREADS TO CORES: ON` gave `+0.6 fps` overall and `+1.2-1.9 fps` in Passes 4-5; switching YAAP KProfiles off Battery made no difference at `2112x960` (`43.4` vs `43.2 fps`).

## Final Presets (`Banners-AIO`, `PIN THREADS TO CORES: ON`, YAAP `Balanced`)

| Setting | FPS Preset (60 FPS — Default) | Fidelity Preset (30 FPS — Cinematic) |
|---|---|---|
| `RESOLUTION` | `1584x720` | `2112x960` |
| `V-SYNC` / `TARGET FPS` | `ON` / `60` | `ON` / `30` |
| `DRAW DISTANCE` | `x0.8` | `x0.8` (or `x1.0`) |
| `SHADOWS` / `SOFT SHADOWS` | `HIGH` / `LOW` | `HIGH` / `LOW` |
| `HIGH RES` / `LONG` / `EXT SHADOWS` | `OFF` / `OFF` / `x1` | `OFF` / `OFF` / `x1` |
| `REFLECTION` / `AO` / `FXAA` | `HIGH` / `LOW` / `ON` | `HIGH` / `LOW` / `ON` |
| `GRASS QUALITY` | `NORMAL` | `HIGH` (fallback `NORMAL` in hills) |
| `PARTICLES` / `WATER` | `HIGH` / `ON` | `HIGH` / `ON` |
| `POST FX` / `FOG VOLUMES` | `NORMAL` / `OFF` | `HIGH` / `ON` |
| `MOTION BLUR` / `AF` | `OFF` / `4x` | `ON` (optional) / `8x` |
| `TEXTURE QUALITY` | `VERY HIGH` | `VERY HIGH` |
