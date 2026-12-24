# The AMD driver crash while CoreGS 2.0 compiles its shaders

TASK-223, 2026-12-23. Follows TASK-170 (the guard that quarantines a variant whose compile ended the process).

## Summary

- **Symptom.** `vkCreateGraphicsPipelines` ends the process (0xC0000005) for some specialised CoreGS 2.0 variants on AMD.
  Players see a shader prepare that starts over again and again, or a game that closes at boot.
- **Cause (High confidence).** A bug in the optimiser of AMD's Windows shader compiler. It reads a null pointer
  (`amdvlk64.dll+0xd37e6e`, read of address 0x78) on some specialised forms of `hw_pixel_uber.frag`, where several separate
  `discard` exits stood in front of `beginInvocationInterlockARB`.
- **Fix.** The early rejections only set a flag, and one `discard` acts on it. The same pixels are rejected before the
  interlock as before. No driver change, no switch and no lost optimisation.
- **It is not intermittent (Confirmed on this PC).** The same variants crash every time. TASK-170 suspected otherwise.

## Setup

Radeon RX 6600 (RDNA2, 1002:73ff), Adrenalin driver 32.0.21045.29003, Vulkan 1.4.315, Windows 11. GT4 v2.00, sources at
9076aad0. Shaders built by the pinned glslangValidator. The interlock module passes `spirv-val --target-env vulkan1.2`; the Vulkan
validation layer was not run.

`tools/pipeline_probe` compiles one variant per process, with the renderer's device features, layouts and state and no pipeline
cache, so each crash belongs to one variant. Known variants: 245 at 2x (236 that compiled and 9 the guard had quarantined).

## What was measured

Variants that crash, shader as it was:

| Set | Crashes |
| --- | --- |
| the 9 quarantined, 3 times each | 27 of 27 |
| all 245 | 9, exactly the quarantined ones |
| all 245, `SPEC_EARLY_Z` 0 (no early rejection) | 0 |
| all 245, `SPEC_EARLY_Z` 1 (`GT4_CORE2_EARLY_OUT=0`, a diagnostic switch) | 49 |
| all 245, `VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT` | 0 |
| the 9, module without the interlock | 0 |

So it takes the driver's optimiser, the interlock and the early rejection together. No single key field explains the 9: 93 variants
that compile share every field value the 9 have in common.

Edited copies of the shader, `SPEC_EARLY_Z` 2:

| Change | Crashes |
| --- | --- |
| no alpha-test `discard` | 10 of 245 |
| no texel sampling inside the interlock | 9 of 245 |
| depth rejection separated from `texel_deferred`, `discard`s kept | 14 of 245 |
| no `coherent`; `coherent` or `volatile` on the depth peek | 9 of the 9 |
| `spirv-opt -O` and four single passes | 9 of the 9 |
| no early return inside the interlock | 9 of 245 |
| **one flag and one `discard`** | **0 of 245** |
| one flag and one `demote`, or no exit at all | 0 of 245 |

The shipped fix against the old shader, on wider sets:

| Set | Old | Fixed |
| --- | --- | --- |
| sampled targets at scales 1x to 12x (735 variants) | 39 | 0 |
| random mixes of known field values (597 variants) | 97 | 0 |
| scanline masks (170 variants) | not run | 0 |
| module without the interlock (245 variants) | not run | 0 |
| `SPEC_EARLY_Z` 1, the diagnostic switch (245 variants) | 49 | **10** |

## Checks of the fix

- **Prepare from an empty cache, first attempt, 0 quarantined:** 1x, 2x, 3x, 4x and 6x. The old build needed 20 attempts at 2x and
  left 9 quarantined.
- **Pictures:** old and fixed builds at 2x, 0 differences in 60 frames of the start-up and menus (12,000 VBlanks) and in 120 frames
  that include an Arcade race in New York (18,000 VBlanks).
- **CTest:** the 63 renderer tests pass, among them the 13 that ended with this crash before. The other 266: 265 pass, 1 known skip.
- **`tests/python/test_pipeline_probe.py`** fails if a second `discard` comes back in front of the interlock.
- **GPU time (`gpu_busy`, ms per VBlank), the same race at 2x, 7 runs each, specialised pipelines in use:** driving 6.03 before and 5.94
  after; standing still 5.84 before and 5.83 after. Single runs vary by about 10% either way, so the fix has no measurable cost and no
  measurable gain in this scene. An earlier set of runs is not used: a stale prepare had both builds on the general pipeline.
- **Not tested:** other tracks, night, rain, split screen, and play by hand in the window.

## Limits

- **Unknown:** what exactly the compiler gets wrong. AMD's driver has no symbols here; the shader's shape was found by experiment, so
  another shape could meet the same bug. The guard of TASK-170 stays for that reason.
- **Unknown:** other cards and drivers. Only this RX 6600 was tested. The RX 6700 XT and RX 6750 XT reports look the same, but
  no crash address from them was compared.
- `GT4_CORE2_EARLY_OUT=0` can still crash on AMD (10 of 245). It is a diagnostic switch, off by default.
- Spec II uses the same shader but was not built or run here.
- A new shader set has a new hash, so every player's shaders are prepared once more, and old quarantine files are ignored.

## Repeating it

Build the probe from the repository root in a VS x64 prompt (output under `private/`):

```
clang-cl /nologo /std:c++20 /O2 /EHsc /W4 /I<VulkanSDK>\Include tools\pipeline_probe\pipeline_probe.cpp /Fe<out>\pipeline_probe.exe
```

Then run `tools/pipeline_probe/probe_variants.py` on a shader cache folder; its header lists the options.
