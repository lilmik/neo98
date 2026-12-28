# High-resolution Direct3D on Apple Silicon

This is a local comparison of `586a51a` and `1cec1a6` on an Apple M2 running macOS 27.3.1. Both apps identify as Neo98 0.2.39. Both used FEX, Metal and Simplified Chinese Windows 98 SE (code page 936). The earlier build already contains the Chinese port and its previous pacing work.

## Benchmark results

One completed run per build and resolution, with the same settings within each pair. No online ranking or comparison to a default project is intended.

| Render size | 3DMark2000 before | After | Change | DEMO3D before | After | Ratio |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1920 × 1080 | 5,884 | 24,669 | +319.3% | 165.45 | 779.30 | 4.71× |
| 2560 × 1440 | 4,312 | 15,912 | +269.0% | 103.70 | 498.00 | 4.80× |

- 3DMark2000 1.1 ran the full custom project with 32-bit color and textures, double buffering, 16-bit Z and hardware T&L. The harness checks the settings summary and the render window dimensions before reading the numeric label on the Overall Score dialog.
- DEMO3D ran at 32 bits, `detail=2`, 18,288 triangles, T&L HAL, DXT1, cube mapping and bump mapping. Its numbers are the median guest-reported frames per second after the first four half-second samples.
- Both benchmarks used `NEO98_UNCAPPED=1` to measure throughput. Normal game launches retain the refresh clock. Each test ran in its own offline clone. No screenshots were taken during the timed scenes.
- The stock guest handled 1920 × 1080. At 2560 × 1440 the original Direct3D 7 runtime rejected device creation even after both color and depth surfaces succeeded. Both 1440p runs used the same private guest clone with the legacy dimension check raised to 4096. See [the compatibility notes for Direct3D 7](https://github.com/UCyborg/LegacyD3DResolutionHack). The benchmark tool does not change the guest runtime. No changes to Windows files are included in the app or repository.

### What the window showed

The guest can draw several frames between two SDL submissions. The following times cover seconds 2 to 16 of DEMO3D. The last column counts successful Metal views and color downloads across the whole optimized run, including the final screenshot.

| Mode | SDL submissions per second, before → after | P95 interval in ms | Maximum in ms | Views / downloads |
| --- | ---: | ---: | ---: | ---: |
| 1080p | 40.7 → 44.8 | 28.7 → 38.8 | 38.2 → 46.1 | 725 / 1 |
| 1440p | 25.4 → 31.5 | 44.5 → 55.4 | 259.4 → 636.4 | 509 / 1 |

At 1440p both uncapped runs had an isolated long frame around 11.5 seconds. The slower tail matters even when the median guest rate improves. The cause of this stall remains unconfirmed. With the normal 60 Hz clock and content comparison enabled, the optimized 1440p run recorded 59.91 distinct frames per second, a 17.2 ms P95 presentation interval and a 26.1 ms maximum.

## A 60 Hz game and the first use of a pipeline

The same first-chapter movement and attack sequence in 《魔法少年》 ran at 1920 × 1080 × 32. The 17-second sample used identical input and screenshot timings. Counting only pixel changes between consecutive SDL submissions gave **27.93 → 58.68 distinct frames per second**. The game submitted 48.53 → 58.68 frames per second. The number of extra HAL submissions between adjacent displays fell from 349 to 0. The optimized launcher also produced 59.59 distinct frames per second without timed screenshots.

The game fills color with DirectDraw and initially clears only depth through Direct3D. Waiting for a color clear missed that opportunity. The first full clear now schedules four common screen-space states once per attachment layout. Disabled blending shares one opaque key. Background callbacks own isolated result slots. A draw may wait if the state is still being built. A failed preparation retries the normal creation path.

For the first attack effect, the largest SDL interval starting between 40.50 and 40.65 seconds was 100.9 ms on the reference, 96.0 ms on an intermediate build that only prepared on color clears and 16.7 ms on the final build. The additive pipeline was queued 36.10 seconds before use. All four states were ready on arrival in this run. The timer recorded no wait at microsecond precision. The driver cache was not cleared, so this is not a guaranteed cold-start time. In the wider 40.0–41.7 second animation window, the longest interval between different pictures was still 52.7 ms.

## Transfer boundaries

An aligned Metal buffer backs eligible BGRA render targets on unified memory. After GPU completion, a synchronous display can borrow the rows without copying them through guest memory. A CPU lock, GDI access, save operation or screenshot still synchronizes guest bytes. The old texture and conversion path handles incompatible formats and failed allocations. Unkeyed A8R8G8B8 texture uploads can also use their current source pointer and row stride directly for 2D, cube, volume and mip levels.

This game locks the surface every frame, so its improvement also depends on faster readback, coalescing repeated notifications and returning to the window after a paced flip. The earlier game capture had another game window open. Background load may differ between captures. The fork numbers measure the combined changes.

## Reproduction

Follow [the local guest and asset setup](MACOS-GAMES-ZH-CN.md) and use a new output directory for each run. Set `DRIVE` to an installed guest that supports the mode, `GAMES` to the local asset root, and `OLD` and `NEW` to the two executable paths. Select `1920x1080` or `2560x1440` for `MODE`.

```sh
python3 tools/benchmark_macos_games.py mark2000 demo3d \
    --drive "$DRIVE" --games "$GAMES" --compare "$OLD" --host "$NEW" \
    --resolution "$MODE" --uncapped --out "build/hd-$MODE"
```

Omit `--resolution` for the original default project. Omit `--uncapped` to test normal pacing. The optional `--content` comparison keeps a previous-frame snapshot and has a measurable cost. The result files stay local. Set `NEO98_METAL_STATS=1` when launching a host directly to inspect preparation, first-use waits, borrowed views and downloads.
