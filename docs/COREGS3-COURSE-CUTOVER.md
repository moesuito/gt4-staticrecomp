# The track drawn by the graphics card, inside CoreGS 2.0's frame (TASK-090, plan of 2026-12-23)

Status: plan. Nothing here is implemented except the pass routing (`native/coregs3/coregs3_routing.*`). It follows
[COREGS3-CEILING](COREGS3-CEILING.md) (what can be saved) and narrows [COREGS3-NATIVE-PIPELINE-HANDOFF](COREGS3-NATIVE-PIPELINE-HANDOFF.md)
to one provable step.

## 1. Why the live world of November saves nothing (C)

- It reads the output of VU1 (`live_world::build_tap_snapshot`) to know textures, UV and fog, so VU1 must still run.
- It draws over the finished frame, in its own storage-image pass. CoreGS 2.0 still draws the same track underneath, and everything
  that depends on the frame (flares, reflections, post effects, the depth of the cars) has to be rebuilt.

## 2. The step

Draw the course **into CoreGS 2.0's own colour and depth targets, at its place in the stream**, with the vertex work of VU1 done by the
vertex shader. The rest of the frame does not know the difference.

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
   rounding, so this shows how many vertices move and by how much.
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
- Exact pixels are not promised from step 2 on. If the GPU's vertices differ, the mode is an option and CoreGS 2.0 stays the default and the
  reference, as AGENTS.md asks.

## 6. Stop rule

Stop and report if after step 1 the program's output cannot be reproduced on the CPU, or if step 5 saves less than a third of the course's
share of the ceiling.
