# The AMD driver crash while CoreGS 2.0 compiles its shaders

TASK-223, 2026-12-23. Follows TASK-170 (the guard that quarantines a variant whose compile ended the process).

## Summary

- **Symptom.** `vkCreateGraphicsPipelines` ends the process (0xC0000005) for some specialised CoreGS 2.0 variants on AMD.
  Players see a shader prepare that starts over again and again, or a game that closes at boot.
- **Cause (Confirmed by a minimal repro).** A bug in the optimiser of AMD's Windows shader compiler. It reads a null pointer
  (`amdvlk64.dll+0xd37e6e`, read of address 0x78) when a `discard` in front of `beginInvocationInterlockARB` can never happen and the
  optimiser proves it. `if (pc.a != pc.a) discard;` before an interlock is enough (`tools/pipeline_probe/amd_repro`).
- **Why it hit us.** The specialization constants turn a real rejection into one that never happens in some variants, for example an
  alpha test that always writes something.
- **Fix.** The early rejections set a flag, one `discard` acts on it, and that `discard` sits inside an `if` on specialization constants
  that is true only when the variant can reject a pixel. The same pixels are rejected as before. No driver change and no switch.
- **It is not intermittent (Confirmed on this PC).** The same variants crash every time. TASK-170 suspected otherwise.

## Setup

Radeon RX 6600 (RDNA2, 1002:73ff), Adrenalin driver 32.0.21045.29003, Vulkan 1.4.315, Windows 11. GT4 v2.00, sources at
9076aad0. Shaders built by the pinned glslangValidator. The interlock module passes `spirv-val --target-env vulkan1.2`; the Vulkan
validation layer (SDK 1.4.341.1) reports nothing on the pipelines that crash.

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

These results first suggested that several `discard`s were the trigger. They are not: a single one is enough when it can never
happen. The first version of the fix (c0462db9) had one flag and one unguarded `discard`. It cured the 245 known variants, and still
crashed on others whose `discard` can never happen. The guard closes that.

| 1,000 made-up variants (alpha and depth tests varied) | Crashes |
| --- | --- |
| one unguarded `discard` (c0462db9) | 273 |
| guarded `discard` (the fix) | 0 |

The minimal shader, one change at a time:

| Change to `amd_repro/crash.frag` | Result |
| --- | --- |
| none; `pixel_interlock_unordered`; no images | crash |
| `crash_realistic.frag` (the condition goes through a small function), with `discard` or with `demote` | crash |
| the condition can be true; `if (false)`; the discard after the interlock; no interlock; optimiser off | compiles |

The first version of the fix (one unguarded `discard`) against the old shader, on wider sets:

| Set | Old | Fixed |
| --- | --- | --- |
| sampled targets at scales 1x to 12x (735 variants) | 39 | 0 |
| random mixes of known field values (597 variants) | 97 | 0 |
| scanline masks (170 variants) | not run | 0 |
| module without the interlock (245 variants) | not run | 0 |
| `SPEC_EARLY_Z` 1, the diagnostic switch (245 variants) | 49 | **10** |

## Checks of the fix

On the final fix (guarded `discard`) unless a line says c0462db9, the first version.

- **Prepare from an empty cache, first attempt, 0 quarantined:** 1x, 2x, 3x, 4x and 6x. The old build needed 20 attempts at 2x and
  left 9 quarantined.
- **Pictures:** old and fixed builds at 2x, 0 differences in 120 frames that include an Arcade race in New York (18,000 VBlanks). On
  c0462db9 also 0 differences in 60 frames of the start-up and menus (12,000 VBlanks).
- **CTest:** 327 of 329 pass, among them the 13 that ended with this crash before; 1 known skip (q07). `python_native_contracts` fails on
  one of its 822 tests: `vulkan_fixture.exe` takes about 41 s on this PC and the test allows 30 s. The fixture itself passes and does not
  use the changed shader. It was faster earlier the same day; why is Unknown.
- **`tests/python/test_pipeline_probe.py`** fails if an early `discard` loses its guard.
- **GPU time (c0462db9; `gpu_busy`, ms per VBlank), the same race at 2x, 7 runs each, specialised pipelines in use:** driving 6.03 before and 5.94
  after; standing still 5.84 before and 5.83 after. Single runs vary by about 10% either way, so the fix has no measurable cost and no
  measurable gain in this scene. An earlier set of runs is not used: a stale prepare had both builds on the general pipeline.
- **Not tested:** other tracks, night, rain, split screen, and play by hand in the window.

## Limits

- **Unknown:** what exactly the compiler gets wrong inside, and whether other shapes meet the same fault. `GT4_CORE2_EARLY_OUT=0` still
  does, and its variants have no early `discard`. The guard of TASK-170 stays for that reason.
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
