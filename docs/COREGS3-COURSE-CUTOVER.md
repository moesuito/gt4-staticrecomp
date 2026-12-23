# The track drawn by the graphics card, inside CoreGS 2.0's frame (TASK-090, plan of 2026-12-23)

Status: steps 1 and 2 are done (sections 7 and 8); the rest is a plan. Only the pass routing (`native/coregs3/coregs3_routing.*`) runs in the game. It follows
[COREGS3-CEILING](COREGS3-CEILING.md) (what can be saved) and narrows [COREGS3-NATIVE-PIPELINE-HANDOFF](COREGS3-NATIVE-PIPELINE-HANDOFF.md)
to one provable step.

## 1. Why the live world of November saves nothing (C)

- It reads the output of VU1 (`live_world::build_tap_snapshot`) to know textures, UV and fog, so VU1 must still run.
- It draws over the finished frame, in its own storage-image pass. CoreGS 2.0 still draws the same track underneath, and everything
  that depends on the frame (flares, reflections, post effects, the depth of the cars) has to be rebuilt.

## 2. The step

Draw the course **into CoreGS 2.0's own colour and depth targets, at its place in the stream**, with the vertex work of VU1 done by
the graphics card (a compute shader since step 2, section 8.1). The rest of the frame does not know the difference.

| Part | Today | With the cutover |
|---|---|---|
| Vertices | VIF unpack and VU1 program on the CPU, GIF packet, parsed again on the GS thread | the model's own data in a GPU buffer, uploaded once; matrix and ITOP per draw |
| GS state (TEX0, TEST, ALPHA, ...) | A+D packets | the same packets: the state path stays |
| Raster, texture, blend, Z | CoreGS 2.0's pipelines | **the same pipelines** in the first step |
| Flares, post, HUD, cars, read-backs | CoreGS 2.0 | unchanged |

Keeping the fragment stage means one unknown at a time: any difference in the picture comes from the vertices.

## 3. Why the course, and why one program first (C)

Night race (Hong Kong Reverse, 6 cars, VBlanks 7,400 to 9,600), `GT4_COREGS3_PASS_COST=1`:

| Part | VU1 path time | data sent to the GS |
|---|---|---|
| course | 57.7% | 64.1% |
| cars | 28.6% | 23.6% |
| car environment map | 11.1% | 9.4% |
| sky, far background, reflection, unnamed | 2.5% | 3.0% |

Of the course, the program at ITOP `0x80` is 1,192 of 1,263 items and 61,173 of 63,959 vertices ([HOOKS](COREGS3-HOOKS.md) section 23). Its
transform is measured: 99.99% of 19,317 vertices within 1 pixel at the native size. The other three course programs stay on the old path.

## 4. Order of work, each with its gate

1. **Vertex exactness, offline.** A CPU reference of program `0x80` that gives the same XYZF2, RGBAQ and ST as the tap, vertex by vertex,
   with the ADC bits. Today's match is within a pixel; the cutover needs the GS's 12.4 position. Open: the fog lane, whose formula is not
   written down, and the cull rule (580 exceptions). Gate: every vertex of the captured frames equal, or the difference named.
2. **The same on the GPU.** The vertex stage in GLSL against the CPU reference, read back through a storage buffer. A shader has no VU
   rounding, so this shows how many vertices move and by how much. **Done: none moves (section 8).**
3. **In the frame, both paths alive.** The course pass drawn from the GPU buffers into CoreGS 2.0's targets, with VU1's course output
   thrown away (`GT4_COREGS3_DROP_PASSES=5` already does that half). VU1 still runs. Gate: picture against the normal run in the night,
   day and rain scenes; race clock, simulation digest and state identical.
4. **VU1 course programs really skipped.** Only packets that a later program does not read may be skipped: the carried matrix, light block
   and double-buffer state must stay right. Gate: every PATH1 byte of the other passes identical to the normal run.
5. **Measure** against [COREGS3-CEILING](COREGS3-CEILING.md) in a `bench` of the agent queue.

Then the cars and the environment map with the same steps, and only afterwards ordinary colour and depth attachments for the opaque part,
which is where the graphics card saves.

## 5. What this step does not give

- The graphics time hardly changes until the attachments of the last paragraph: the same pixels go through the same pipelines.
- The flare read-back wait stays (about 4 ms per frame on this notebook).
- **Corrected after step 2:** the vertices of the graphics card are exact (section 8), so they give no reason for a different pixel. Step 3 can ask
  for identical frames. Two things can still change a pixel and are tested there: the order of the draws and the CPU work CoreGS 2.0
  does today on each triangle (section 8.6). The mode stays an option until then, and CoreGS 2.0 stays the default and the reference.

## 6. Stop rule

Stop and report if after step 1 the program's output cannot be reproduced on the CPU, or if step 5 saves less than a third of the course's
share of the ceiling.

## 7. Step 1: result (2026-12-23)

The CPU reference is `native/coregs3/coregs3_course_program.{hpp,cpp}`; each rule names the microcode address it comes from.

**Every track vertex of the five captured frames is equal to VU1's, bit for bit, with no tolerance (C).** The gate of step 1 is met.

### 7.1 Which code runs (C)

ITOP `0x80` only converts the item in place (`0x1810`: position to float, UV / 4096). The **MSCAL stub** of each item picks the output loop:

| Loop | Frustum test and clipper | Facing test | Track-program items in the five frames, all passes |
|---|---|---|---|
| `1EC8` | no | none, two-sided | 775 |
| `2058` | no | keeps the positive side | 3,130 |
| `2070` | no | keeps the negative side | 0 |
| `2300` | yes | none, two-sided | 345 |
| `27A8` | yes | keeps the positive side | 2,325 |
| `2AD8` | yes | keeps the negative side | 0 |

There are 24 stubs, `0x28` bytes apart. The twelve from `0x1CE8` run the ITOP program first. The twelve from `0x1B08` ignore the ITOP and take
float input; five reflection items per frame use them. In both sets each loop has two stubs, the first of which also kicks the state packet
at TOP+0xD9. Entering a stub eight bytes later keeps the constants of the previous item.

### 7.2 The formulas (C)

Constants of the draw, eight qwords at TOP+0xC1: columns `c0..c3`, `scale`, `offset`, `limit`, `guard`.

```
clip   = ((c0*x + c1*y) + c2*z) + c3          every step rounded to single
Q      = 1 / clip.w                           cut to single, not rounded
ndc    = min(clip, limit) * Q                 all four lanes
out    = offset + ndc * scale                 X, Y = out.xy in 12.4 (low 16 bits), Z = 24 bits of out.z
S,T,Q  = u*Q, v*Q, Q                          RGBA = the input colour, unchanged
```

**Fog** is the fourth lane of the same line: `fog = floor(offset.w + scale.w * min(w, limit.w) / w)`. The game sets the three values in
`0x4A40B0` from a distance `D` and a floor `f`: `limit.w = max(D, 0)`, `offset.w = 255f + 0.1`, `scale.w = 255 - 255f`. So there is no fog
up to `D`, and beyond it the fog follows `1/w`, not `w` (HOOKS 33.2 had a linear fit).

**ADC** (the vertex closes no triangle) is set when any of these holds:

1. it is one of the first two vertices of its strip;
2. clip loops: the three vertices are beyond the same frustum plane;
3. clip loops: a vertex is off the screen and the triangle leaves the guard band, twice the screen in x and y (`guard` = 0.5, 0.5, 1, 1).
   The clipper then emits what is left as its own strip, before the item's;
4. one-sided loops: the triangle faces away or has no area. With `d0 = ndc[k-2] - ndc[k-1]` and `d1 = ndc[k-1] - ndc[k]`, let `e` be the
   difference that starts at an even strip vertex and `o` the other one. The sign tested is `e.x*o.y - o.x*e.y`. A triangle that goes to
   the clipper is tested in clip space instead, because a vertex may be behind the eye.

**The 580 facing exceptions** (HOOKS section 6; that count was on the car pass and was not repeated here). Two causes are visible in this
capture. The loops `1EC8` and `2300` have no facing test: their drawn triangles split 12,924 to 13,426 between the two signs. The one-sided loops
test the floats *before* the 12.4 cut, so slivers change sign on the screen: 360 of 63,123 drawn triangles, plus 2,124 with zero screen
area. That these explain all 580 is **High confidence**.

### 7.3 Counts

Night race, VBlanks 7398..7402, `gt4_coregs3_course compare`. An item is tied to its GIF packet by address and tag, never by vertex values.

| Vertices | Compared | X, Y, Z, fog, ADC, RGBA, Q | S, T |
|---|---|---|---|
| **course** | 306,535 | 306,535 equal | 306,535 equal |
| cars (ground shadows and the like) | 6,755 | 6,755 equal | 3,465 equal |
| environment map, far background, reflection | 6,580 | 6,580 equal | 6,580 equal |
| **all strips** | 319,870 | 319,870 equal | 316,580 equal |
| clipper polygons (86) | 324 | 324 equal | 324 equal |

All 6,575 items were compared; 6,505 are exact in every field.

**The only difference: S and T of 3,290 vertices in 70 car-pass items.** These items have no UV and texturing is off in their GIF tag, so the
GS never reads S and T (C). VU1 multiplies whatever an earlier item left in the buffer. The tool follows that for the programs that convert
UVs, but not for the car body's, which keeps its normals there. The tool still counts them as differences and exits with 1.

**Against the microcode itself.** The capture never uses `2070` and `2AD8`, and it clips little.
`scripts/coregs3_bench/course_oracle/run.sh` runs the recompiled microcode and the reference on random items: 60,000 items, 1,946,963
strip vertices and 721,004 clipper vertices over the six loops with integer and float input, **0 different** (C).

"Exact" means equal to this project's recompiled VU1 (round to nearest, no denormals, largest value instead of infinity), which is what the
game shows today. It says nothing about rounding on a real PS2.

### 7.4 What the GLSL version needs

| Per | Inputs |
|---|---|
| vertex | position (3 x int32 after the VIF's delta sums; float for the direct stubs), UV (2 x int32), RGBA8, index inside its strip |
| item | output loop, input kind, first vertex, strip lengths |
| draw | the eight constant qwords |

- **ADC needs the two previous vertices.** The shader must fetch positions `k-2` and `k-1` from the buffer and project them again.
- **Take the constants from the uploaded packet, not from VU0.** The EE cuts the product `column * value` where the host rounds it, so a rebuilt
  matrix is off in the last bit. In 35 of the 50 course uploads, VU0 at the call does not hold the uploaded matrix at all. The guard band is
  missing from the capture's packet copy; it is at PGL +0xFD0 (`GT4_COREGS3` captures it with the camera).
- **Constants persist** across items and draws until a stub loads new ones, whatever the pass.
- **Rounding.** `precise` arithmetic and a corrected `1/w` (cut, where a GPU is only close) are the two places where X, Y, Z may move. Z is
  the tightest: near 2^23 a float has steps of half a unit to one unit.
- **Facing on the floats, not on the screen.** The hardware's own culling runs after the 12.4 cut and would lose or add slivers.
- **The clipper** touched 101 triangles in five frames. Hardware clipping gives the same surface, not the same vertices. An exact mode can
  keep those triangles on the CPU.
- **Loops without the frustum test** still emit vertices for whatever they are given, and X and Y wrap at 16 bits. Whether the game ever gives
  them geometry that leaves the 4096-pixel window is **Unknown**.

### 7.5 Limits and reproduction

One scene, dry, at night, one circuit. Rain, day and split screen were not captured; the formulas do not depend on the scene, but which
loops and stubs appear may.

- `ctest -R native_coregs3_course_program`: hand-made vertices, no game data.
- `gt4_coregs3_course compare <tap> <scene> [--list n]`: the table above, under a second.
- `scripts/coregs3_bench/course_oracle/run.sh [items per stub]`: needs the private generated VU1 code, which it copies only under `build/`.

## 8. Step 2: result (2026-12-23)

The shader is `native/hw_gs/shaders/coregs3_course.comp`. **It gives the bits of the CPU reference on both graphics cards of this PC, in every
field, with no tolerance (C).**

| Items | Compared | NVIDIA RTX 3060 Laptop (621.47) | Intel UHD Graphics (101.7095) |
|---|---|---|---|
| captured, five frames, all passes | 6,575 items, 319,870 vertices (306,535 of the course) | 0 different | 0 different |
| random, six loops, both input kinds | 60,000 items, 2,195,775 vertices | 0 different | 0 different |

Compared: X, Y, Z, fog, ADC, RGBA, S, T, Q, the cull reason, the packed index list, the draw command and the clipper marks. Both builds of the
shader (8.2) gave this on both cards. The random items include `w` negative, zero and tiny, X and Y beyond 16 bits, saturated Z,
triangles without area, products around the smallest normal value, and any bit pattern as input (denormals, infinities, NaNs).

### 8.1 A compute shader, one workgroup per item

- ADC needs the two previous vertices. The up to 64 vertices of an item are the 64 invocations of a workgroup, so each is transformed once
  and its neighbours read it from shared memory. A vertex shader would transform three.
- The output is CoreGS 2.0's own 32-byte vertex (`gpu::GpuVertex`), with an index list that leaves out what the GS does not draw. Of the
  306,535 course vertices, 81,864 end a drawn triangle.
- The raster, texture, blend and depth stay CoreGS 2.0's.

### 8.2 Why it is exact, and on which devices

- Every VU value is held as raw bits. Comparisons, integer and fixed-point conversions and `1/w` (a long division) are integer code.
- Only one add and one multiply use the float unit, both `NoContraction`. Vulkan rounds them correctly, but leaves the direction open. The shader
  asks for round to nearest, and for infinities and signed zeros to be kept (`SPV_KHR_float_controls`).
- **The NVIDIA driver declares neither denormal mode.** Results below the smallest normal value are therefore settled with integers and do not
  depend on what the driver does with them.
- A device that does not declare those two modes uses the second build, `HWR_COURSE_INTEGER=1`, where add and multiply are integer code too. It
  needs nothing but 32-bit integers. That it is exact on an Adreno 740 is **High confidence**; no such device was tested.
- No `shaderFloat64`, no `shaderInt64`, no device feature. Six storage buffers in one stage: Vulkan only promises four, so the runner checks.

### 8.3 Buffers

Twins in `native/coregs3/coregs3_course_batch.hpp`.

| Binding | Record | Bytes | Changes |
|---|---|---|---|
| 0 items | first vertex, count, constants, loop and input kind, strip-start bits, first index, XYOFFSET | 32 per item | per frame |
| 1 input | position 3 x 32 bits, UV 2 x 32 bits, RGBA8 | 24 per vertex | static model data |
| 2 constants | the eight qwords of TOP+0xC1 | 128 per upload | per draw |
| 3 vertices | `GpuVertex`; byte 29, unread by the pipelines, holds the cull reason and ADC | 32 per vertex | written by the shader |
| 4 indices | 3 x 32 bits per drawn triangle | (count - 2) x 12 per item | written by the shader |
| 5 draws | `VkDrawIndexedIndirectCommand`, clipper count, clipper bits | 32 per item | written by the shader |

**Order.** An item owns a fixed range of `indices`, known before the dispatch, and one draw command at its own position. Inside the item the drawn
triangles are packed in strip order. Items keep their order because their commands do, and Vulkan draws indirect commands in order. A single
packed list for all items would need a sum over all workgroups, or an atomic counter that loses the order. This way a batch is a range
of commands the CPU knows without reading anything back.

### 8.4 The clipper

- The shader marks a triangle that goes to VU1's clipper and leaves it out: **101 triangles, in 48 of 6,575 items**, as the reference counts.
- The marks are read back by the tool only. In the game a read-back would stall, so the CPU has to know beforehand which items to run
  through the reference. A test of the item's bounding box does it: not when its eight corners are inside the guard band, nor when all are
  beyond one frustum plane. Of the 2,670 items of the clip loops it picks **420 (84 per frame) and misses none** of the 48. It is in the tool
  (`may_clip`), not in the game.

### 8.5 Cost

GPU time of one frame's items (1,315 items, 63,974 vertices, all passes), timestamps around the dispatch, median of 1,000 runs after 500 to
warm up, five frames, `bench` job:

| Card | Float unit | Integer build |
|---|---|---|
| RTX 3060 Laptop | 0.033 to 0.039 ms | 0.065 ms |
| Intel UHD Graphics | 0.44 to 0.51 ms | 0.77 ms |

- A first run gave the same numbers, but a compiler ran outside the queue meanwhile; the table is the clean repetition.
- On the Intel card the float build sits at one of two levels, 0.44 or 0.51 ms, probably its clock (**Hypothesis**).
- Per frame 1.5 MiB in (nearly all of it static vertices; items and constants are about 45 KiB) and 2.7 MiB out.
- This is the dispatch alone, on a card that does nothing else: not the upload, the barriers or the raster.

### 8.6 What step 3 needs: the seam in CoreGS 2.0

Today: `FrontEnd::Kick` builds `Batch`; `core2::Renderer::ProcessBatch` translates it (`TranslateBatchHooked`), finds the targets and the texture and
fills a `DrawBatch`; `core2::Gpu::Draw` copies the vertices into its ring and defers a `vkCmdDraw`.

**Proposed seam: a second vertex source in `DrawBatch`.** Next to `vertices` and `draws` it gets a range of course items. `Gpu::Draw` then
binds the course vertex and index buffers and records `vkCmdDrawIndexedIndirect` (stride 32) over that range. Everything else of the batch
stays. The compute dispatch of a frame's items goes before the first render pass that uses them.

| Part | What happens to it |
|---|---|
| Vertex format | the same record. The shader already subtracts XYOFFSET, as `MakeVertex` does |
| GS state (TEX0, TEST, ALPHA, ...) | still A+D packets through the front end. An item with a state packet (2,400 of 6,575) can end a batch; the others continue it |
| Place in the stream | a marker in PATH1 where the item's GIF packet was. It must also leave PRIM, the vertex queue and the RGBAQ, ST and FOG latches as the packet would |
| Clipper polygons | the CPU's vertices, drawn from the ring before the item's own command, as VU1 kicks them |
| Flat shading | not met: 0 flat items in the capture. A flat item needs the last vertex's colour, so refuse it |

**What the CPU knows today from the vertices and will not know:**

1. *The drawn rectangle* (`t.rect`): sizes the targets, marks them as drawn and decides read-backs and texture overlaps. Use the projected box
   of the item cut by SCISSOR, or the whole SCISSOR. It may only be too large; how many extra read-backs that causes must be counted.
2. *Per-triangle scissor.* The interlock and colour-attachment paths already use one scissor for the batch.
3. *Which triangles share a pixel.* Without pixel interlock, `Gpu::Draw` puts barriers between overlapping triangles by their CPU positions. Such
   a device needs the colour-attachment path or keeps the old one.
4. *Culling in `ShouldDraw`.* Triangles outside SCISSOR or without coverage reach the raster and draw nothing. One case differs: a triangle that is
   wholly outside before the 16-bit wrap could come back in after it. In the capture 0 drawn triangles have a vertex outside the 4096-pixel window.
5. *Values that depend on the batch:* S and T lose bits when all Z are equal (`ApplyStRounding`), Q = +0 becomes the smallest normal value, and the
   autoflush compares a triangle with its texture when both are in the same memory. Batches where these could matter keep the old path.

**Depth** needs nothing new: Z is the same 24-bit integer, tested by the same pixel stage.

### 8.7 Open risks

- The input of the captured items is the unpacked VIF data. Step 3 must build it from the model once, and notice when the game changes it.
- Items that read a channel an earlier item left in VU1 memory need that data copied into their own input.
- The rectangle of point 1 above is the largest unknown: too large a one can cost read-backs that eat the gain.
- One scene, dry, at night. Two GPU vendors; AMD and Adreno were not run.

### 8.8 Reproduction

- `ctest -R hw_coregs3_course_gpu`: 6,000 random items on every Vulkan device, both builds; checks that the edge cases are present and that
  one wrong bit in any output is noticed. The Vulkan validation layer reports nothing on either card.
- `gt4_coregs3_course gpu <tap> <scene> [--device n]`, `gpu-random <items> [--device n] [--seed n]`, `gpu-cost <tap> <scene> [--device n]`.
