# vk_pipeline_variants

One header, `vk_pipeline_variants.h`: the program-side helpers (`VKX_*`) over `vk_core`'s `VkFormatPipelines` table. With dynamic rendering a pipeline is tied to the attachment formats and the sample count of the pass it draws into, so a subsystem keeps one pipeline per pass it can meet. These helpers build those variants from one `VkGraphicsPipelineCreateInfo`, look up the one for the open pass, build a missing one on the spot with a log line, and remember keys that cannot be built so a failure is logged once, not every frame. MIT.

It sits beside `vk_core` and not in it: it logs through `sys_log` (`LOG_ERROR`, `LOG_INFO`), while `vk_core` is silent unless the program sets a callback.

## Files

| File | |
|---|---|
| `vk_pipeline_variants.h` | The header. Header only; nothing to compile |
| `tests/vk_pipeline_variants_tests.cpp` | The GPU test (headless, no window) |
| `tests/build_and_run.bat` | Builds and runs it with MSVC |

## Entry points

All inline in `vk_pipeline_variants.h`; each has a comment that is the reference.

| Call | What it does |
|---|---|
| `VKX_CreatePipelineVariants(ctx, base, keys, keyCount, table, who)` | Builds one pipeline per key from `base` (the single-attachment `VkPipelineRenderingCreateInfo` must be first in `base.pNext`), overwriting the attachment formats and sample count. Uses `ctx.pipelineCache`. Skips keys already present or recorded as failed. Returns the `VkResult` of the first key; a later key's failure is logged and tolerated |
| `VKX_ScreenKeys(ctx, out[2])`, `VKX_PrewarmKeys(ctx, out[2])` | The two keys every screen-drawing subsystem builds up front: the 8-bit SDR format and the HDR float scene format |
| `VKX_ForActivePass(ctx, table)` | The variant for the open pass (`VK_ActivePipelineKey`), or `VK_NULL_HANDLE`; the caller skips its draw |
| `VKX_ForActivePassLogged(ctx, table, who, missLogged)` | The same, logging one error per caller-kept flag on a miss |
| `VKX_PipelineForActivePass(ctx, table, who, noPassLogged, build)` | The same, but a miss calls `build(&key, 1)`, then logs one info line "pipeline created mid-frame" (a gap in the prewarm set) |
| `VKX_PassOpen(ctx, who, logged)` | True when a pass is open; otherwise logs one error per flag |
| `VKX_PairComplete(ctx, first, second, who, pairLogged)` | True when both pipelines of a pair exist; logs one error per flag when only one does |
| `VKX_KeyFailed`, `VKX_MarkKeyFailed`, `VKX_ForgetFailedKeys`, `VKX_ForgetTable` | The failed-key list (below) |
| `VKX_Empty(table)`, `VKX_DestroyAll(ctx, table)` | Is the table empty; hand every pipeline to `VK_DeferDestroy`, clear the table, forget its failed keys |

## Integration

- Copy the folder (one header) and put it on the include path; `#include "vk_pipeline_variants.h"`.
- It includes `vk_core.h` (the `vk_core` module, with its own include paths) and `sys_log.h` (the `sys_log` module; link `sys_log.cpp`, or a stub `Log::write`).
- Build each subsystem's pipelines once at init with `VKX_CreatePipelineVariants` and the keys it can meet; bind `VKX_ForActivePass(ctx, table)` at draw time. Call `VKX_DestroyAll` in the subsystem's shutdown.

## Tests

`tests\build_and_run.bat [c++17|c++20]` (MSVC) builds the `vk_core` sources from the folder beside this one, plus the test, and runs it. It needs a Vulkan 1.3 device and prints `SKIP: no Vulkan 1.3 device` (exit 0) without one. Each run ends with `N checks, 0 failures`.

It builds real pipelines on a headless context (vertex shader only, rasterizer discard) and covers: a table of three keys and their lookup, an absent key, a repeated create (nothing built twice), the open-pass lookups (no pass, a match, a miss, the logged-once flags), the pair check, `VKX_DestroyAll`, the screen keys, the lazy build with its "created mid-frame" line, and the failed-key memory (a key marked by hand, a key that does not fit the eight-entry table, a create info the helper refuses, forgetting at `VKX_DestroyAll` and `VKX_ForgetTable`). Not covered: a pipeline the driver itself refuses to build.

## Rules and traps

- The failed-key list is process-wide inline state keyed by the table's address, for one owner thread. A table must go through `VKX_DestroyAll` (or `VKX_ForgetTable` in a destructor) before its storage is reused, or a new table at that address inherits the entries. The list holds 32 entries; when full it logs once and retries at each use.
- Never bind a pipeline built for another format: it is undefined behaviour. A null result means skip the draw.
- Nothing selects or builds a pipeline while no pass is open; `VKX_PassOpen` says so.
- The header is a copy of the engine's former `sys_graphics/vk_pipeline_variants.h` with a licence line added; programs that vendor it keep it byte-identical to this master.
