# The track and the cars drawn by the graphics card, inside CoreGS 2.0's frame (TASK-090, plan of 2026-12-23)

Status: the track (sections 7, 8 and 9) and the cars (section 10) are done; section 11 is about the time of the graphics card. The game has the track on the graphics card behind
`GT4_COREGS3_COURSE=1` and every other VU1 program behind `GT4_COREGS3_CARS=1`, both off by default. The plan follows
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
| Vertices | VIF unpack and VU1 program on the CPU, GIF packet, parsed again on the GS thread | VIF unpack stays; the item's input is copied from VU1 memory (24 bytes per vertex) and the graphics card runs the program |
| GS state (TEX0, TEST, ALPHA, ...) | A+D packets | the same packets: the state path stays |
| Raster, texture, blend, Z | CoreGS 2.0's pipelines | **the same pipelines** in the first step |
| Flares, post, HUD, cars, read-backs | CoreGS 2.0 | unchanged |

Keeping the fragment stage means one unknown at a time: any difference in the picture comes from the vertices.

**Changed for step 3: the input is VU1's own memory, not the game's model.** The item is taken at its MSCAL, on the VU1 worker, from the buffer
at TOP. That input is exact by construction: there is nothing to rebuild, no model to follow when the game changes it, and a value an
earlier item left in the buffer is there as VU1 would see it. The cost is a copy per item per frame, and the VIF unpack stays.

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
3. **In the frame, with the program really skipped** (steps 3 and 4 of the first plan, made one). `GT4_COREGS3_COURSE=1` takes each item of the
   track program on the VU1 worker, puts a compact record in PATH1 in place of its GIF packet, and does not run the microprogram. What the
   program would leave in VU1 for a later one is written by hand. Items that cannot be proven the same run as before, counted by cause.
   Gate: **identical pictures**, cycles, race clock, simulation digest and state, and a verify mode that also runs the microcode.
4. **Measure** against [COREGS3-CEILING](COREGS3-CEILING.md) in a `bench` of the agent queue.

Then the cars and the environment map with the same steps, and only afterwards ordinary colour and depth attachments for the opaque part,
which is where the graphics card saves.

## 5. What this step does not give

- The graphics time hardly changes until the attachments of the last paragraph: the same pixels go through the same pipelines.
- The flare read-back wait stays (about 4 ms per frame on this notebook).
- **Corrected after step 2:** the vertices of the graphics card are exact (section 8), so they give no reason for a different pixel. Step 3 can ask
  for identical frames. Two things can still change a pixel and are tested there: the order of the draws and the CPU work CoreGS 2.0
  does today on each triangle (section 8.6). The mode stays an option until then, and CoreGS 2.0 stays the default and the reference.

## 6. Stop rule

Stop and report if after step 1 the program's output cannot be reproduced on the CPU, or if step 4 saves less than a third of the course's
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

## 9. Step 3: result (2026-12-23)

`GT4_COREGS3_COURSE=1` (off by default): the graphics card draws what VU1's track program makes, inside CoreGS 2.0's frame, and the
microprogram does not run for those items. **Pictures, processor cycles, race clock, simulation digest and state are identical to the normal
run (C)**, in v2.00 and in Spec II. It saves 13% of the game's processor time in the night race and 21% in the licence replay. It does not
lower the graphics card's time.

### 9.1 How an item travels

1. **VU1 worker.** The 48 entries of the 24 output stubs (`0x1B08` on, `0x28` apart, each also at +8) point to our function in the program table.
   The generated VU1 code is not edited: a header made at configure time (`scripts/coregs3_course_stubs.py`) renames the entries, and no new
   runtime capsule was needed. The function reads the item at TOP, decides whether it can go, sends the state packet at TOP+0xD9 as an ordinary
   GIF packet and then a record: 176 bytes, plus 24 per vertex.
2. **Ring.** The record takes the place of the item's GIF packet, so the order of PATH1 is kept without any extra ordering.
3. **GS thread.** The front end treats it as the packet: PRIM, vertex queue, latches and the ends of batches come out the same. A batch holds
   runs of ordinary primitives and runs of course items.
4. **Graphics card.** One dispatch per submission, in a command buffer of its own that goes first in the same `vkQueueSubmit`. A dispatch
   cannot be recorded inside a render pass, and this way no pass is cut in two and one barrier serves every draw. The shader writes
   three vertices per triangle; the draws use the ordinary pipelines.

The record is the whole input, so the GS thread can always run the exact CPU reference instead. It does so for batches whose registers
depend on vertex values: constant depth (S, T and Q are rounded, chapter 02.4) and a direct-colour texture that may overlap the frame.

### 9.2 What a later program can still see

`scripts/coregs3_bench/vu1_liveness.py` follows the decrypted microcode from every entry and lists what each program reads before it writes.

| Left by the track program | Live? | Why |
|---|---|---|
| `vf23`-`vf26`, `vf28`-`vf31` (constants) | yes | the stubs entered at +8 keep them |
| `vf27` (= `vf26`) | yes | same |
| `vf9.zw` | yes | read by the programs at ITOP `0x1278` to `0x12C8` |
| the item converted in place (`0x1810`) | yes | a second output stub may run on the same buffer |
| qword `0x366`, lanes x and y | yes | the clip loops leave the packet's address and a zero count there; found by the verify mode, not by reading |
| qwords `0x367` to `0x36C`, output at TOP+0xF2, clip flags, `vf7`, every other register | no | always written before they are read |
| end address (TPC) | no | GT4 never continues a program with MSCNT |

Three proofs that this is all:

- **Verify mode.** `GT4_COREGS3_COURSE_VERIFY=N` also runs the microcode on every Nth item and compares registers, memory and packet.
- **Poison.** `GT4_COREGS3_COURSE_POISON=1` checks every item *and* fills everything the table calls dead with garbage. Night race, 7,700
  VBlanks: 1,371,234 items checked, **0 different**; 89.7 million register lanes of garbage and the same pictures, cycles, clock and state.
- **Random items.** The course oracle, now with random registers before each item: 36,000 items, 0 different.

### 9.3 What goes to the graphics card, and what does not

| Scene | Items | Vertices | may reach the clipper | reaches the eye plane | GIF tag |
|---|---|---|---|---|---|
| v2.00 night race | 91.6% | 92.9% | 6.5% | 0.6% | 0 |
| v2.00 Arcade (menus, showroom, race) | 93.8% | 92.9% | 7.0% | 0.04% | 0.02% |
| v2.00 licence replay | 81.3% | 82.8% | 17.0% | 0.3% | 0.01% |
| Spec II night race | 91.8% | 91.0% | 8.9% | 0.1% | 0.03% |
| Spec II George V race | 91.2% | 90.4% | 9.1% | 0.6% | 0.02% |
| Spec II George V, recorded lap | 95.8% | 95.6% | 4.0% | 0.4% | 0 |

The last three columns are shares of the vertices that stay on the microcode; 0.05% more of the recorded lap leaves the 4096-pixel window.
Nothing is guessed: an item is refused when its tag, strips, fog constants, numbers or position are not the proven ones. Of the items taken,
the GS thread expanded 34,529 (138,136 vertices) in the night race for constant depth and 2,108 for a direct-colour texture.

### 9.4 The drawn rectangle

The box of an item is its projected bounds, cut by SCISSOR. In one licence frame 143 of 290 batches get a larger rectangle than before (area 1.06
to 4.29 million pixels, up to 386 pixels on a side). In the scenes above it causes **no extra read-back and no target growth**
(`scripts/coregs3_bench/course_rect_cost.py` compares the counters of an off and an on run).

### 9.5 A fault of CoreGS 2.0 found on the way

The licence replay sometimes shows blocks missing from the emblem over the car. The first suspicion was the new path, and the commit
message of `eff9399b` blames indexed drawing; **that was wrong**. The published rc18 does it too (3 of 8 runs), and so does this build with the switch off.

- **Cause (C).** The pixel shader reads the depth once before the interlock and drops what already fails (IN-492). A batch that lowers the depth
  is noted, so that the next one waits. The note was made *before* the batch's own waits, and a wait empties the list. When the batch also
  sampled a target, its note was lost and the next batch read old depth.
- **Fix.** The note is made after the waits. `GT4_CORE2_PEEK_ORDER=0` brings the old order back. It costs about one wait in six VBlanks.
- **Proof.** The scene at 3x, two runs at a time: old order 14 of 24 runs broken (9 of 12 with the course switch off, 5 of 12 with it on),
  new order **0 of 24**. CTest `hw_core2_peek_order` draws the case: with the old order words are wrong in every run, with the new one the
  frame equals the reference at 1x.

This is the one change that acts with the switch off. The plain triangle lists of `eff9399b` stay: they are proven and need no index buffer.

### 9.6 Gates, on the final build

Each scene runs with the switch off and on at the same time. Frames, race clock, simulation digest, state dump and cycles must all be equal.

| Scene | Scale | Frames compared | Result |
|---|---|---|---|
| v2.00 night race | 3x; 1x with verify and poison | 47; 38 | identical |
| v2.00 Arcade | 1x, 3x | 92 each | identical |
| v2.00 licence replay | 1x, 3x | 35 each | identical |
| Spec II night race | 3x (1x before the fix of 9.5) | 121 each | identical |
| Spec II George V race | 3x (1x before the fix of 9.5) | 171 each | identical |
| Spec II George V, recorded lap | 1x, 3x | 71 each | identical |
| switch off against the published rc18, v2.00 night race | 3x | 13, 8,997 VBlanks | identical |

- CTest: 49 of 49 without a graphics card (coregs3, mtvu, M3), 42 of 42 on it (`hw_core2_*`, `hw_coregs3_*`). `hw_core2_peek_order` failed in
  the full round because the test did not reach its case; it was corrected and then passed 3 of 3. Python: 831 run, 0 failures, 54 skipped.
- The end of the licence replay differed by 396 cycles between two *pairs* of runs, never inside a pair, with the same clock, digest and state.
  The emulated disc drive gives the game the PC's time of day, so runs compared by cycles have to start together (**High confidence**).

### 9.7 Speed

`scripts/coregs3_bench/course-bench.sh`, kind `bench` (alone on the PC), 3x, no window, order off, on, on, off, a fresh copy of the
prepared shader cache per run, 0 deferred pipelines. Plain Release build. Means in ms per VBlank:

| | night off | night on | change | licence off | licence on | change |
|---|---|---|---|---|---|---|
| CPU of the whole process | 17.15 | 14.81 | **-13.6%** | 17.98 | 14.35 | **-20.2%** |
| GS thread CPU | 7.06 | 6.45 | -8.6% | 6.84 | 5.41 | -20.8% |
| VU1 programs | 2.57 | 1.65 | -35.7% | 4.86 | 2.30 | -52.7% |
| `gpu_busy` | 5.71 | 5.90 | +3.3% | 2.98 | 3.13 | +4.8% |
| wall, no frame limit | 8.57 | 8.04 | -6.1% | 7.61 | 6.22 | -18.3% |

**Against the ceiling.** [COREGS3-CEILING](COREGS3-CEILING.md) was measured on a busy PC, so its milliseconds do not compare. Repeated with
`CEILING=1` under the same conditions as above, night race: without the track's packets the GS thread needs 2.38 ms less and the
graphics card 1.47 ms less. The track's share of the VU1 programs (55%) is another 1.4 ms.

| ms per VBlank, night race | Ceiling | Reached | Share |
|---|---|---|---|
| GS thread | 2.4 | 0.6 | 26% |
| VU1 worker | 1.4 | 1.0 | 70% |
| both | 3.8 | 1.6 | **42%** |
| graphics card | 1.5 | none, 0.2 more | 0 |

- **The stop rule is passed** (a third of the processor share), but not by the GS thread alone.
- What is left on the GS thread is per batch, not per vertex: the packet parser and the vertex translation fell, while texture, palette and
  target look-ups and `Gpu::Draw` stayed (`cpu_summary.py`). A draw holds 2.6 track items on average in the night race and 4.9 in the
  licence replay, which gains more.
- The graphics card gains nothing, as section 5 says: the same pixels go through the same pipelines, plus the dispatch.
- Frames above 60 per second are not the use case. At 60 FPS the gain is a cooler processor and more room for the slow frames, not more frames.

### 9.8 Limits and next steps

- One PC, NVIDIA with pixel interlock. In the game, Intel and AMD were not run; the shader itself is exact on Intel (section 8). Rain and split
  screen were not run either. Without interlock every triangle waits for the one before, as today.
- The record costs a copy per item; the VIF unpack stays on the processor.
- **Next, by size:** (1) batches: a table of textures and states on the graphics card, so that a run of track items with different textures is one
  draw; this is the rest of the 2.4 ms. (2) The car programs with the same method (28.6% of the VU1 path). (3) Colour and depth attachments
  for the opaque part, the only step that lowers the graphics card's time.

### 9.9 Reproduction

- `ctest -R "native_coregs3_course_item|native_coregs3_vu1_lighting|hw_coregs3_course|hw_core2_peek_order"`, no game data.
- `SCALE=3 scripts/coregs3_bench/course-identity.sh <night|arcade|licence|spec2-night|spec2-george|george-lap> <exe>`; add
  `GT4_COREGS3_COURSE_POISON=1` for the verify mode.
- `scripts/coregs3_bench/course-bench.sh <night|licence|showroom> <exe>`; `CEILING=1` for the ceiling.

## 10. Step 4: result, the cars (2026-12-23)

`GT4_COREGS3_CARS=1` (off by default, on its own or with the track's switch): the graphics card also draws what every other VU1 program
makes: the cars, their environment map, the sky, and the track parts with a light of their own.

**Pictures, processor cycles, race clock, simulation digest and state are identical to the normal run (C)**, with the cars alone and with track and
cars, in v2.00 and in Spec II (10.6). What it saves depends on the scene: 8% of the game's processor time in the showroom, 3% on top of the
track in the licence replay, and **nothing measurable in the night race** (10.7).

### 10.1 Census: which programs run

`GT4_VU1_CENSUS=<first>-<last VBlank>` counts and times the items of the 24 output stubs. Share of VU1's time, per VBlank of the window;
the runs shared the PC, so the shares count and the milliseconds do not.

| Program (ITOP) | What it does | Night race | Licence | Arcade race | Showroom | Spec II night | Spec II George V lap |
|---|---|---|---|---|---|---|---|
| none, and `0x0080` | the track (steps 1 to 3) | 71.1% | 86.0% | 58.2% | 1.6% | 62.2% | 65.5% |
| `0x1058`, `0x10A8` | paint, sphere map | 8.2% | 4.1% | 12.4% | 21.0% | 10.9% | 6.9% |
| `0x1278`, `0x12C8` | paint of the environment map, cube map | 1.0% | 0 | 2.7% | 0 | 0 | 10.0% |
| `0x0B08`, `0x0B48` | nine qwords, plain | 5.7% | 3.0% | 9.5% | 12.1% | 9.8% | 8.1% |
| `0x00D8` to `0x0418` | nine qwords, 4th, 8th and 16th power | 6.8% | 5.5% | 10.5% | 0 | 0 | 0 |
| `0x0570` to `0x0960` | sixteen qwords, 4th, 8th and 16th power | 0 | 0 | 0 | 26.7% | 7.3% | 2.2% |
| `0x14D8` to `0x1508` | gain, bias and limit on the colour | 3.1% | 1.3% | 6.6% | 38.6% | 6.4% | 3.5% |
| `0x00A0` | two keys blended | 2.3% | 0 | 0 | 0 | 0 | 0 |
| `0x16F8` | one brightness from a table | 1.6% | 0.1% | 0.1% | 0 | 3.4% | 3.8% |
| `0x0C68`, `0x0E60`, `0x1608` | mirror, planar coordinate | 0.2% | 0.1% | 0 | 0 | 0 | 0 |

- The showroom of the Arcade scene is VBlanks 6,800 to 7,800 with the bench's card, not 4,100 to 6,500. It is the scene with the most VU1
  work, and 98% of it is not the track's: 1,539 items and 67,168 vertices per VBlank.
- Without the track, VU1 spends 29% of its time in the night race, 14% in the licence replay and 42% in the Arcade race on these programs.

### 10.2 Every program is a conversion, a lighting routine and an output loop

An ITOP address is one of five **conversions** (`0x1908`, `0x1878`, `0x1810`, `0x1990`, `0x1A38`) or none, 0x10 bytes apart, in front of one of 15
**lighting routines**; the routine works on the item in place and then jumps to one of the six output loops of section 7, which the shader has.
`native/coregs3/coregs3_vu1_lighting.{hpp,cpp}` is an exact CPU reference of 14 routines with all their conversions. Against the recompiled
microcode, random memory and random registers: 84 entries, 2,000 items each, all 1,024 qwords of VU1 memory equal, **0 different (C)**
(`course_oracle/run.sh`). Corrections to [HOOKS](COREGS3-HOOKS.md) section 14, whose formulas were close but not exact:

- `0x0250` adds the constant colour to an accumulator that still holds the *next* vertex's product with the first two matrix rows. That is
  the slip behind the two pixels HOOKS 14.3 could not explain. The last vertex reads whatever lies after the item.
- `0x0EA0` applies the matrix before `1/|D|`, `0x0CA8` after it.
- The paint's colour is not clamped: it goes past 255 and the GS takes the low eight bits.
- ERLENG rounds its square root and then its division; RSQRT and DIV cut.

### 10.3 Two ways for an item

1. **Nothing runs on the processor** for the nine- and sixteen-qword routines and both paints. The record gains float normals (12 bytes per
   vertex) and the light block (96 to 256 bytes); the shader lights the vertex and goes on with the output loop. ERLENG, RSQRT and DIV are
   integer code: long division, and a square root of 48 bits, one bit per step.
2. **The program runs as microcode, the output loop does not**, for every other program and for numbers the shader does not get. This is exact
   for any program by construction. The routines left here do little per vertex (`0x1508` family, `0x16F8`, `0x00A0`) or are rare.

`GT4_COREGS3_CAR_LIGHT=0` sends everything the second way, to measure what the first is worth.

**One depth.** The front end rounds the texture coordinates of a batch whose Z are all equal (chapter 02.4) and needs its vertices. The sky is
such a batch: a flat picture through a matrix whose z and w do not depend on its x and y. The reader sees that from the item's bounds and the
matrix, and the item stays on the microcode; without the rule all of the sky was sent and then computed on the GS thread again.

**Direct-colour textures.** Step 3 sent items with one back to the CPU, because a texture that is a drawn target is chosen, and copied, by the part
a batch samples. The paint's environment map is such a texture. Now the whole texture stands for the part, and the vertices are computed on
the CPU only where that could change the answer: a target that covers the texture partly, a batch that draws into its own texture, or a
texture pack that looks a clamped texture up by its extent.

### 10.4 What a later program can still see

| Left by a lighting program | Live? | What is done |
|---|---|---|
| lit colours at TOP+0x80, the paint's coordinate at TOP+0x40 | rarely | a marker (a NaN that names the item) in their place; whoever reads the channel next has the value computed first |
| converted positions, UVs, and lane z of the paint's normals | yes | written, as for the track |
| `vf19.zw`, `vf20.zw` | no | `0x12C8` reads them, but they only reach `vf9.zw`, which every output loop sets again |
| every other register | no | all 48 stub entries with all 90 item programs: nothing else is read before it is written |

Few items read a lit value of the item before: two per VBlank in the night race. The marks of 64 items are kept; what is still marked when a
place is used again is computed then. Together that is 300 values per VBlank of the night race run, 170 of the
licence replay and 65 of the Arcade scene, on the processor.

The proofs are those of section 9.2: the verify mode, garbage in everything called dead, and random items. A repetition of the first found
that the check itself compared a colour of the paint above 255 with its low byte (216 words, no picture affected); both sides are now cut
to what the GS reads, and lane by lane the values in VU1 memory are compared whole.

### 10.5 What goes to the graphics card, and what does not

Runs at 1x with track and cars. Shares of the vertices of the car items; the track's are those of section 9.3 within a point.

| Scene | On the graphics card | may reach the clipper | one depth (the sky) |
|---|---|---|---|
| v2.00 night race | 97.7% | 0.2% | 2.2% |
| v2.00 Arcade (menus, showroom, race) | 94.7% | 1.1% | 4.3% |
| v2.00 licence replay | 87.9% | 0.6% | 11.5% |
| Spec II night race | 95.4% | 1.0% | 3.6% |
| Spec II George V race | 93.3% | 1.0% | 5.7% |
| Spec II George V, recorded lap | 90.8% | 1.3% | 8.0% |

The eye plane and the 4096-pixel window refuse less than 0.01%. In the night race 93% of the car vertices were lit by the shader too, in the
Arcade scene 56%: in its showroom the `0x1508` family, which stays in the microcode, is 39% of VU1's time. The sampled part of a texture was never needed.

### 10.6 Gates, on the final build (sources at eb00ad48)

`course-identity.sh` runs `off`, `both` (track and cars) and `cars` at the same time. Frames, race clock, digest, state dump and cycles must be
equal to `off`, and every expected frame must have been compared.

| Scene | Frames, each side | 1x | 3x |
|---|---|---|---|
| v2.00 night race | 47 | identical | identical |
| v2.00 Arcade (menus, showroom, race) | 92 | identical | identical |
| v2.00 licence replay | 35 | identical | identical |
| Spec II night race | 121 | identical | identical |
| Spec II George V race | 171 | identical | identical |
| Spec II George V, recorded lap | 71 | identical | identical |

- **Switches off, against the build of step 3 (2b78f96b), 3x:** night race, Arcade and licence replay of v2.00 and the recorded lap of Spec II (47, 92,
  35 and 71 frames), identical, cycles included.
- **Verify and poison, track and cars, 1x:** night race 5,586,755 items against the microcode, 0 differ; Arcade scene with the showroom 3,412,838 items,
  0 differ. Garbage in everything called dead, and the pictures, cycles, clock, digest and state are still those of the normal run.
- **The shader:** 192,112 random lit vertices and 731,781 of the output loops on each card (RTX 3060 Laptop and Intel UHD Graphics), both
  builds, 0 different. The integer square roots equal the host's on all 16,777,216 mantissas and exponent parities.
- CTest without a graphics card 51 of 51; on it 42 of 42. Python: 831 run, 0 failures, 54 skipped.
- Two runs of the first round failed for a reason outside the game: the wrapper of one gate deleted the frames of another. The checker
  refuses an empty comparison, and both were repeated with the frame count checked.
- A run of an earlier build differed from its reference by 396 cycles in the licence replay, the number of section 9.6, with everything else
  equal; the final build did not. The cause given there, the PC's time of day, was not proven here either.

### 10.7 Speed

`course-bench.sh`, kind `bench` (alone on the PC), 3x, no window and no frame limit, order off, track, both, both, track, off, a fresh copy of the
prepared shader cache per run, plain Release build. Means in ms per VBlank; `+-` is half the distance between equal runs.

| | off | track | track and cars |
|---|---|---|---|
| **Night race:** CPU of the whole process | 16.57 +-0.41 | 14.12 +-0.13 (-14.8%) | 14.13 +-0.17 (-14.7%) |
| GS thread CPU | 6.36 +-0.15 | 5.89 +-0.03 | 5.58 +-0.15 (-12.2%) |
| VU1 programs | 2.80 +-0.03 | 1.74 +-0.00 | 1.20 +-0.00 (-57.3%) |
| `gpu_busy` | 5.17 +-0.55 | 5.44 +-0.36 | 4.99 +-0.01 |
| wall | 8.02 +-0.30 | 7.33 +-0.11 | 6.88 +-0.02 (-14.3%) |
| **Licence replay:** CPU of the whole process | 20.03 +-0.72 | 16.12 +-0.08 (-19.5%) | 15.62 +-0.04 (-22.0%) |
| GS thread CPU | 7.37 +-0.33 | 5.83 +-0.02 | 5.62 +-0.12 (-23.7%) |
| VU1 programs | 4.50 +-0.16 | 2.30 +-0.01 | 2.10 +-0.01 (-53.3%) |
| `gpu_busy` | 2.91 +-0.06 | 3.05 +-0.05 | 3.11 +-0.04 (+7.0%) |
| wall | 7.58 +-0.23 | 6.17 +-0.08 | 6.05 +-0.05 (-20.2%) |
| **Showroom:** CPU of the whole process | 15.91 +-0.34 | 16.04 +-0.68 | 14.68 +-0.12 (-7.8%) |
| GS thread CPU | 6.52 +-0.12 | 6.52 +-0.17 | 4.18 +-0.07 (-35.9%) |
| VU1 programs | 3.64 +-0.04 | 3.63 +-0.06 | 1.26 +-0.00 (-65.3%) |
| `gpu_busy` | 4.05 +-0.04 | 4.19 +-0.00 | 4.42 +-0.03 (+9.0%) |
| wall | 6.77 +-0.07 | 6.78 +-0.10 | 4.59 +-0.01 (-32.2%) |

**The night race does not pass the bar of this step.** The brief asked the cars for at least 5% of the process CPU; the census, scaled from the track's
result, promised about 7% there. A longer comparison, four runs a side over 3,600 VBlanks, gives 14.19 +-0.22 ms with the track and 14.30 +-0.28 ms
with track and cars. CPU time per thread in the race window of those runs says where the gain goes:

| ms per VBlank, mean of 4 | track | track and cars |
|---|---|---|
| GS thread | 6.18 | 6.00 |
| EE thread | 4.49 | 4.47 |
| VU1 worker | 3.13 | 2.55 |
| a thread of the NVIDIA driver | 0.00 | **0.77** |

- The driver's thread **polls** (C): sampled, a third of its time reads the clock and the rest is locks, 0.2 ms waits and the driver's own code; no
  function of the game is on its stack. It took 0.72 to 0.84 ms in every run with the cars and none in every run with the track alone.
- It wakes with the cars alone, and also with their lighting left to the microcode; not when other programs use the PC. The bench's own GPU
  timestamps are not the cause. **Why the cars wake it is Unknown**, and nothing in this code was found to change it.
- The showroom shows the same gap: the two threads save 4.4 ms and the process 1.2 ms. The driver's thread was not measured there.
- All of this is without a frame limit, on one driver (621.47). Whether it also polls at a steady 60 frames, on AMD or on Intel is **Unknown**.
- The lighting on the graphics card (the first way of 10.3) was compared with the second in one bench of an earlier build, the licence replay:
  no difference (16.21 +-0.32 against 16.22 +-0.07 ms). Its worth in the showroom was not measured.

### 10.8 Limits and next steps

- One PC, NVIDIA with pixel interlock. The shader is exact on Intel, the game was not run on it; no AMD, no rain, no split screen.
- **Next, by what the numbers say:** (1) find out whether the driver's thread also costs at 60 frames per second in a window, which decides whether
  the night race gains anything for a player; (2) fewer batches on the GS thread, as section 9.8 already asks: a car item is a batch of one or two
  items, so the cars gain least from the present path; (3) the marks of skipped lit values cost 0.13 ms per VBlank in the night race, most of
  it for places used again.

### 10.9 Reproduction

- `ctest -R "native_coregs3_vu1_lighting|native_coregs3_course_item|hw_coregs3_course"`, no game data.
- `gt4_coregs3_course gpu-random-lit <items> [--device n]`; `scripts/coregs3_bench/course_oracle/run.sh` for the microcode and the square roots.
- `SCALE=3 scripts/coregs3_bench/course-identity.sh <scene> <exe>` compares `both` and `cars` with `off`; `SIDES` picks others.
- `SIDES="off track both" scripts/coregs3_bench/course-bench.sh <night|licence|showroom> <exe>`.
- `scripts/coregs3_bench/vu1_disasm.py <image> <from>-<to>` lists the microcode.

## 11. Step 5: result, the time of the graphics card (2026-12-23)

### 11.1 The native path on the Intel card

`GT4_HW_ADAPTER="Intel(R) UHD Graphics"` (11th generation, driver 101.7095, with pixel interlock, the attachments of IN-481 on by default).

- **A fault first (C).** With a prepared shader cache and a native switch on, the game could die at the start: 8 of 8 starts with one build, 1 of 8 with
  the build of step 4, none with the switches off or without a cache. The course's compute pipeline was created on the renderer's thread while the
  variant worker created pipelines from the cache. One at a time now (`pipelineCreationMutex`): 0 of 20. No player is affected, since the
  native switches are off. That it is the driver and not our use of it is **High confidence**: Vulkan allows both calls at once, and the RTX never failed.
- **Pictures and simulation are identical there too (C):** night race, Arcade and licence replay of v2.00 at 1x and 2x (11.7).
- **Speed, 1x, track and cars on against off:** night race `gpu_busy` 8.93 to 8.67 ms (-3%), process CPU 21.4 to 19.3 ms (-10%), GS thread -4%. On
  this card the native path does not cost the graphics card anything.

### 11.2 Method

- **Isolated cost.** `GT4_CORE2_GPU_PROFILE_AT=<vblank>,<vblank>,...` with `GT4_CORE2_GPU_PROFILE_ORDER=1`: in those VBlanks every command waits for the one
  before and is timed alone. `scripts/coregs3_bench/gpu_profile_table.py` adds them up by cause. Nine or ten frames per scene, spread over the scene.
  What overlaps in a normal frame is counted twice, so the sum is above `gpu_busy`; the shares say where to look, not what a change will give.
- **What a change gives** is only `gpu_busy` in a `bench` run. Equal runs on the Intel card mostly agree within 2%.
- **The clock of the RTX.** Without a frame limit the notebook card runs at 1,500 to 1,880 MHz in a race and 1,100 to 1,230 MHz in the showroom, and falls while
  the PC warms up, so equal runs differed by up to 11%. `course-bench.sh` now logs the clock of every run. `gpu_busy` times that clock brings the four
  baseline runs of the night race within +-1.8%. Tables give both.

### 11.3 Where the time goes

Track and cars on. ms per VBlank of isolated time (share, commands per VBlank):

| Cause | RTX 3x night | RTX 3x licence | RTX 3x showroom | Intel 1x night | Intel 1x licence | Intel 1x showroom |
|---|---|---|---|---|---|---|
| opaque with a Z test | 1.90 (34%, 242) | 1.77 (42%, 234) | 0.82 (18%, 131) | 3.67 (39%, 225) | 3.64 (43%, 182) | 1.87 (22%, 132) |
| blend (Cs-Cd)As+Cd | 0.80 (14%, 77) | 0.57 (14%, 77) | 0.84 (19%, 95) | 1.63 (17%, 72) | 1.52 (18%, 64) | 2.01 (24%, 99) |
| memory into targets (patches) | 0.51 (9%, 124) | 0.41 (10%, 88) | 0.85 (19%, 267) | 0.63 (7%, 120) | 0.50 (6%, 87) | 1.15 (14%, 266) |
| uploads, decode, palettes | 0.58 (10%, 172) | 0.26 (6%, 92) | 0.44 (10%, 127) | 1.03 (11%, 161) | 0.60 (7%, 87) | 1.10 (13%, 127) |
| full screen, blended | 0.41 (7%, 3) | 0.38 (9%, 4) | 0.87 (19%, 21) | 0.23 (2%, 3) | 0.57 (7%, 4) | 0.69 (8%, 8) |
| fills and clears | 0.39 (7%, 24) | 0.40 (10%, 15) | 0.34 (8%, 15) | 0.59 (6%, 16) | 0.35 (4%, 10) | 0.34 (4%, 11) |
| full screen, not blended | 0.37 (7%, 4) | 0.20 (5%, 3) | 0.21 (5%, 4) | 0.55 (6%, 6) | 0.63 (7%, 5) | 0.33 (4%, 7) |
| other blends | 0.20 (4%, 33) | 0.03 (1%, 6) | 0.02 (1%, 3) | 0.37 (4%, 32) | 0.17 (2%, 16) | 0.53 (6%, 21) |
| opaque without a Z test | 0.26 (5%, 34) | 0.07 (2%, 5) | 0.05 (1%, 3) | 0.37 (4%, 40) | 0.15 (2%, 7) | 0.10 (1%, 4) |
| destination alpha test | 0.07 (1%, 14) | 0.01 (0%, 1) | 0.09 (2%, 12) | 0.14 (1%, 12) | 0.04 (0%, 1) | 0.35 (4%, 12) |
| tone | 0 | 0.11 (3%, 1) | 0 | 0 | 0.19 (2%, 1) | 0 |
| self copies | 0.09 (2%, 32) | 0.00 (0%, 1) | 0 | 0.15 (2%, 32) | 0.01 (0%, 1) | 0 |
| total | 5.59 | 4.22 | 4.54 | 9.37 | 8.37 | 8.48 |

Not in the table: the course dispatch, timed on its own, takes 0.16 ms per VBlank on the RTX and 0.72 ms on the Intel card in the night race; and
composition and presentation, because these runs have no window.

### 11.4 The remedies

Each has a switch of its own, off by default, and acts with the native path or without it.

| Switch | What it does | Aims at |
|---|---|---|
| `GT4_CORE2_SAMPLED=2` | textures and palettes are read through the texture unit, four words of a bilinear sample in one access (IN-564) | the shading of every textured batch |
| `GT4_CORE2_ROP_DEPTH=1` | opaque batches with a depth test go through colour attachments and a real depth attachment (IN-560) | "opaque with a Z test" |
| `GT4_CORE2_ROP_ADD=1` | the blends that are exact on whole 8-bit values go through attachments (IN-561) | "other blends", and fewer passes |
| `GT4_CORE2_HAZARD_RECTS=1` | commands wait only for those that touch the same pixels (IN-562, row R2 of TASK-182) | barriers |
| `GT4_CORE2_LAZY_CLUT=1` | a palette load nobody reads is never recorded (IN-563) | barriers and dispatches |

**Why an exact depth test is possible (C).** GT4 tests depth with GEQUAL on Z24 only (all 15,559 tested batches of the six maps). Z * 2^-32 is exact in a 32-bit float
for 24 bits. The pixel stage writes the integer Z that the GS compares. Because that is the rasteriser's depth rounded down, `depth_less` holds and the GPU may still
reject hidden fragments before shading. The GS words are written at the same time, so nothing else in CoreGS 2.0 changes.

**What fixed-function blending cannot do (C).** `(Cs - Cd) As + Cd` is the largest blend (14 to 24% of the time). The GS rounds the sum of both products down; the GPU
rounds it to nearest. A bias of half a step would correct that, but it has to be taken from the source colour, which the GPU clamps at zero first: for a dark
source the result is one too high. So it is left alone.

### 11.5 What they give

`course-bench.sh`, kind `bench`, no window, no frame limit, a prepared shader cache per side, sides forwards and then backwards. Track and cars are on in every side.
`gpu_busy` against the baseline; `+-` is half the distance between equal runs. "By clock" multiplies each run by its logged clock.

| Scene | Baseline | Barriers (`HAZARD_RECTS` + `LAZY_CLUT`) | and the depth attachment |
|---|---|---|---|
| RTX 3x licence | 3.30 +-0.02 | 2.84 +-0.00 (**-14.0%**) | 2.71 +-0.03 (-19.4%, own baseline 3.37) |
| RTX 3x showroom | 4.60 +-0.12 | 4.05 +-0.09 (-12.0%; by clock **-9%**) | 3.70 +-0.02 (-19.6%; by clock -16%) |
| RTX 3x night race, 4 runs a side | 5.56 +-0.34 | 5.17 +-0.23 (-7.0%; by clock **-8.0% +-0.7%**) | 4.79 +-0.18 (-13.9%; by clock -9.7% +-1.8%) |
| Intel 1x licence | 6.26 +-0.11 | 6.22 +-0.15 (none) | 6.26 +-0.06 (none, own baseline 6.23) |
| Intel 1x night race | 8.78 +-0.06 | 8.81 +-0.01 (none) | 8.77 +-0.00 (none) |
| Intel 1x showroom | 6.84 +-0.03 | 6.61 +-0.01 (**-3.4%**) | 6.56 +-0.01 (-4.1%) |

- **The barriers are the remedy for the RTX.** They cost no processor time that can be measured. In the licence replay `HAZARD_RECTS` alone gives -8.3%.
- **The depth attachment is not worth it on the RTX.** The GS thread needs 7 to 17% more (24 render passes per VBlank become 108 in the licence replay). In the
  night race the whole process went from 13.9 to 23.7 ms in all four runs. That the rest is the polling thread of the NVIDIA driver from section 10.7 is a
  **Hypothesis**: the same jump was also seen in some baseline runs of the licence replay.
- **Nothing helps the Intel card in the races.** This was the first aim of the step, and it is not reached.

**Ceiling of the barriers.** `GT4_CORE2_CEILING_BARRIERS=1` leaves out every barrier that orders dependent work (wrong pictures). Licence replay: about -17% on the RTX and -5% on
the Intel card. The two exact switches already reach most of the first.

### 11.6 What did not pay

- **Textures through the texture unit.** The expectation was that storage image reads are the slow part of a weak card. It is wrong for these two: fetched one by one,
  the licence replay is 8% slower on the Intel card, gathered 9.5% slower; on the RTX 1 to 2% slower, inside the noise.
- **The additions.** Exact, but no gain on top of the first version of the depth attachment in the licence replay: RTX 3.52 to 3.54 ms, Intel 6.26 to 6.38 ms.
- **The depth attachment on the Intel card.** Timed alone, an opaque batch is 26% cheaper through it (3.42 to 2.53 ms per VBlank, licence replay). `gpu_busy` does not
  fall. **Why is Unknown**; what overlaps in a real frame hides it, and the passes between attachments and storage writes are new cost.
- **A wrong result on the way.** The gather first read its coordinates three words too early, and 34 of 35 frames differed. The synthetic test had passed, because no stream in
  it filtered bilinearly. The test has such a stream now and fails with the fault; the speed above was measured again after the correction.

### 11.7 Gates, on the final build

`course-identity.sh` ran `off`, the two barrier switches, and those with the depth attachment at the same time; the native path is on in the last two. Frames, race clock,
digest and state dump of every scene are equal to `off`.

| Scene | Frames, each side | RTX 1x | RTX 3x | Intel 1x | Intel 2x |
|---|---|---|---|---|---|
| v2.00 night race | 47 | identical | identical | identical | identical |
| v2.00 Arcade | 92 | identical | identical | identical | identical |
| v2.00 licence replay | 35 | identical | identical (cycles: below) | identical | identical |
| Spec II night race | 121 | identical | identical | | |
| Spec II George V race | 171 | identical | identical | | |
| Spec II George V, recorded lap | 71 | identical | identical | | |

- **Cycles** are equal in every run but the licence replay at 3x on the RTX, where two of seven gates (one on an earlier build) found 396 cycles less in the run with
  **everything off**, never in the others of the same gate; everything else was equal, and both repeats on the final build passed. It is the number of
  sections 9.6 and 10.6. Here it also came inside a group of runs started together, so the PC's time of day (9.6) does not explain it by itself. **Reviewed later the same day: the published rc18 does it too.** Licence replay at 3x, three
  games started together, five rounds each: rc18 gave 396 cycles less in all three games of one round and in no other (3 of 15 runs), this
  build 0 of 15; 16 runs of rc18 one after the other were equal. So it is older than this work and comes from the moment the games start, as
  section 9.6 supposed: the game reads the PC's clock, seconds included (`sceCdReadClock`), and a group can straddle a second (**High confidence**).
- **Every new switch off, against the build of 9ceb63e7, 3x on the RTX:** licence replay and night race identical, cycles included.
- **Every new switch on at once** (textures and additions too): licence replay identical, RTX at 3x and Intel at 1x.
- **CTest:** 48 of 48 without a graphics card. On it 46 tests per card, 0 failures at the end. On the first round `hw_core2_rop` failed on the RTX and `hw_core2_self_copy_draw` on
  the Intel card, both with equal images: the first started before its variants were compiled and now compiles them first, the second needs the path without attachments and now
  asks for it.
- **Python:** 831 run, 2 errors, 65 skipped. Both are timeouts of 15 to 20 s, alone too: `test_real_windows_audio_and_input_fixture_if_built`, whose program was built before this step and waits for
  the real audio device, and `test_native_card_lock_refuses_overlapping_game_process`, which times out with the build of 9ceb63e7 as well. Both passed in step 4, so something
  in the PC's present state is the likely cause. **Reviewed (C):** the default sound device of the PC, a USB headphone adapter, had stopped answering;
  `waveOutOpen` on it took 7.2 s and then failed over, against 0.01 to 0.14 s for the other devices. Run both again with a working device before a merge.
- **Validation layer**, licence replay to VBlank 1,500, both cards: one error, `VUID-VkSubpassDependency-srcSubpass-02243`, in the baseline too. The storage pass declares its
  self-dependency without the by-region flag. Adding the flag would be wrong by itself: batches that sample another target inside the pass wait for other pixels than their own.
  Those batches need a pass of their own first; not done here. The new passes are clean.

### 11.8 A tile-based phone (Hypothesis)

No phone was run. What the numbers here suggest for an Adreno 740:

- **Barriers.** The two switches record fewer full barriers and dispatches, which drain a tile-based card too. They should help, and are the first to try.
- **The depth attachment alone would probably hurt.** 108 render passes each load and store the tiles. It pays there only if the blended batches stay in the same pass, reading
  the frame in the tile (`VK_EXT_rasterization_order_attachment_access`; to be checked on the device). Neither card of this PC has that extension, so it cannot be tested here.
  With it, the opaque and the blended part of the scene would need no storage writes and no interlock. The exact depth test of this step is the groundwork.
- **Textures.** The result of 11.6 says nothing about Adreno, whose storage image reads take another path. `GT4_CORE2_SAMPLED` is a cheap test there.

### 11.9 Next

1. Decide whether `GT4_CORE2_HAZARD_RECTS` and `GT4_CORE2_LAZY_CLUT` become the default. They are exact and act without the native path as well, but were only measured with it.
2. The Intel card: find what holds it. The isolated costs do not predict it, so leave whole classes of batches out of a real frame and measure `gpu_busy`.
3. The phone: the same two switches, then blending in the tile on top of the depth attachment.

### 11.10 Reproduction

- `ctest -R "hw_core2_(rop|hazard_rects|lazy_clut|sampled)"`; `GT4_HW_ADAPTER=<name of the card>` runs the renderer tests on another card.
- `GT4_HW_ADAPTER="Intel(R) UHD Graphics" SCALE=2 scripts/coregs3_bench/course-identity.sh night <exe>`.
- `SIDES="both rects" SIDE_RECTS="GT4_COREGS3_COURSE=1 GT4_COREGS3_CARS=1 GT4_CORE2_HAZARD_RECTS=1 GT4_CORE2_LAZY_CLUT=1" CARD=rtx scripts/coregs3_bench/course-bench.sh licence <exe>`.
- `scripts/coregs3_bench/gpu_profile_table.py <log> ...` for the table of 11.3.
