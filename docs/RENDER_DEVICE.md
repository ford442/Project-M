# Render device

Every GPU call projectM makes goes through one seam, `Renderer::Device`. It has two
backends: `Gl::GlDevice` (OpenGL 3.3 core, GLES 3, WebGL 2) and, with `ENABLE_WEBGPU`,
[`Wgpu::WgpuDevice`](#the-webgpu-backend). The seam is Phase A of the WebGPU backend: with
the renderer and the WASM host both on it, a second backend meant implementing two
interfaces, not editing forty files.

Phase A changes no behaviour. `GlDevice` issues the GL calls the renderer used to
make itself, in the same order (see [Equivalence](#equivalence)).

Phase B moves the interface to WebGPU's shape on GL, one step at a time:
[pipelines](#pipelines) (B1.1/B1.2, #354), [uniform buffers](#uniform-buffers) (B1.3),
[bind groups](#bind-groups) (B1.4), [render passes](#render-passes) (B1.5) and the
[render graph](#render-graph) (B2). From pipelines on, GL calls are no longer issued in
the old order (state already applied is skipped), so equivalence means identical pixels,
not identical call traces; see [Equivalence](#equivalence) for what each step was checked
against. Phase C, the shader path (HLSL to WGSL, with reflection from the tree), is in:
[ADR 0002](adr/0002-wgsl-shader-path.md). Phase D0 took GL's binding model out of the interface
([No GL shape](#no-gl-shape), #396): textures only through bind groups, sampler units from each
program's layout, buffers by handle, vertex inputs, scissor and dither on the pass. D0.5 took out
what was left that depended on something bound earlier ([No bound state](#no-bound-state-d05)): render
targets, uniforms, constant vertex attributes and the host's GL state. Phase D is
[`WgpuDevice`](#the-webgpu-backend).

## Layout

| File | What it holds |
|------|---------------|
| `src/libprojectM/Renderer/Device/DeviceTypes.hpp` | Handles, enums and descriptors: `TextureDesc`, `PipelineDesc`, `RenderPassDesc`, `StateSnapshot`, `ResourceState`, ... No GL. |
| `Renderer/Device/RenderDevice.hpp/.cpp` | `IRenderDevice`, `ICommandList`, `Device::Current()`, `ScopedDevice`, `Device::Commands()`. |
| `Renderer/Device/ResourceStateTracker.hpp/.cpp` | The validation layer (see [Validation](#validation-feedback-hazards)). |
| `Renderer/LineRenderer.hpp/.cpp` | Lines and dots as instanced quads: every wave, shape outline and, with its shaders, the motion vectors. |
| `Renderer/Device/Gl/GlEnums.hpp/.cpp` | Device enums to `GL_*`. The only place a `GL_*` constant appears for the renderer. |
| `Renderer/Device/Gl/GlDevice.hpp/.cpp` | The GL backend: `GlDevice` (resources, programs, pipelines, queries). |
| `Renderer/Device/Gl/GlCommandList.cpp` | The GL backend's `GlCommandList` (render passes, state, draws, copies), declared in `GlDevice.hpp`. |
| `Renderer/Device/Wgpu/` | The WebGPU backend, only in `ENABLE_WEBGPU` builds (see [The WebGPU backend](#the-webgpu-backend)). |
| `Renderer/UniformRingBuffer.hpp/.cpp` | The ring per-draw uniform blocks are written to; each engine owns one (`EngineContext::UniformRing()`). |
| `Renderer/UniformBlocks.hpp/.cpp` | The built-in shaders' std140 blocks: slots, the block registry, the C++ mirrors, `UniformBlockWriter`. |
| `Renderer/RenderGraph.hpp/.cpp` | The frame as declared passes, transient targets and their pool. |

`Renderer/Platform/` (context creation, the GL loader) is the other place GL is
allowed. `Renderer/OpenGL.h` stays where it is because the tests include it
through `tests/libprojectM/TestGl.hpp`.

## The model

- **Handles are values.** `TextureHandle`, `RenderTargetHandle`, `ProgramHandle`,
  `BufferHandle`, ... each wrap an id; id 0 is "none" (`Valid()` is false), and
  `RenderTargetHandle{0}` is the default framebuffer. On GL an id *is* the GL object
  name, so the C API's GL framebuffer and texture ids (`projectm_opengl_render_frame_fbo()`,
  burn-in textures, `dual_fbo_get_*()`) pass straight through as `{id}`.
- **Two interfaces.** `IRenderDevice` creates, re-specifies and destroys
  resources and answers capability queries. `ICommandList` sets state, records
  passes and draws, copies, blits and reads back. A third, `IGlInterop`
  (`IRenderDevice::GlInterop()`, nullptr on a device that is not GL), is for hosts that
  share projectM's GL context: it captures, restores and resets that context's state and
  binds its framebuffers. The renderer never uses it to draw.
- **Every draw is inside a render pass.** `BeginRenderPass(RenderPassDesc)` names its
  target, sets the viewport and applies the load op (`Load` keeps the contents,
  which Milkdrop's feedback passes depend on; `Clear` replaces them); `EndRenderPass()`
  ends it. Copies, blits and readbacks name their source target and attachment. See
  [Render passes](#render-passes).
- **Immediate on GL.** Commands execute as they are issued, and queries
  (`Viewport()`, `IGlInterop::BoundRenderTarget()` and `CaptureState()`) ask the
  context. The one cache is the pipeline state the command list applied (see
  [Pipelines](#pipelines)), and it is dropped whenever a host could have changed GL.
- **Milkdrop-shaped, not a general RHI.** The interface covers fullscreen quads,
  the warp mesh, waveform lines and points, the blur chain, sprites, readback and
  the host compositor. A few GL-isms are kept for bit-identity and marked as such:
  `RenderPassDesc::dither`, `RasterState::lineSmooth`, `PixelOrder::Bgra`, an invalid
  `TextureBinding::sampler` (the texture's own parameters). A backend without them
  ignores them. Since D0 the interface has no texture units to activate, no bind points,
  no vertex array objects and no capability switches ([No GL shape](#no-gl-shape)).

### Which device

`Device::Current()` is the device a `ScopedDevice` installed on this thread, or
else the process-wide `GlDevice` (created on first use and never destroyed,
because static objects may still release handles during static destruction).
Resource wrappers (`Texture`, `Sampler`, `Shader`, `Framebuffer`, `VertexBuffer`,
`CopyTexture`, `FlashLimiter`, `BlurTexture`, ...) capture `&Device::Current()`
when they are constructed and use that device for their lifetime. Free functions
and static helpers use `Device::Commands()`.

Each engine (`ProjectM` instance) owns a `GlDevice` in its `EngineContext`, and
`ScopedEngineContext` installs it as a `ScopedDevice` on every entry point and in
the preset prepare job, so an engine's resources and its validation tracker are its
own. The `EngineContext` outlives everything the engine creates (it is the first
`ProjectM` member, and prepared presets hold a reference), so captured device
pointers never dangle. Code outside any engine (the WASM host's compositor, tests)
uses the process-wide device.

`GlDevice` keeps no per-context state, so a device is not tied to one GL context.
Calls need the right context current, as before.

## What moved behind it

| Before | Now |
|--------|-----|
| `Framebuffer`, `TextureAttachment` | `RenderTargetHandle`s; attachments are `TextureDesc` + `CreateTexture()`. `TextureAttachment` takes a `Device::TextureFormat`. |
| `Texture`, `Sampler`, `TextureManager`, `MilkdropNoise` | `TextureHandle`/`SamplerHandle`, `Device::TextureFormat`, `FilterMode`, `WrapMode`, `PixelOrder`. |
| `Shader` | `ProgramHandle`; `BeginCompileProgram()`/`FinishCompileProgram()` keep the deferred (KHR_parallel_shader_compile) link. Since D0 a program is a `ShaderModuleDesc`: its source per language plus its `BindGroupLayoutDesc`. |
| `VertexBuffer`, `VertexArray`, `VertexIndexArray`, `Mesh` | `BufferHandle`s written by handle; since D0 `VertexArray` is `VertexInput` (a `VertexInputHandle`: the buffers a draw reads), and the attribute layout is the pipeline's `VertexLayout`. |
| `BlendMode` | Removed: blending is part of each draw's `PipelineDesc` (`Device::BlendState`). |
| `CopyTexture`, `BlurTexture`, `FlashLimiter`, `PresetTransition` | Commands on the device, each draw through a pipeline. |
| Preset drawables (`Border`, `CustomShape`, `CustomWaveform`, `Waveform`, `Filters`, `MotionVectors`), `MilkdropSprite`, `ProjectM.cpp` | Commands on the device. |
| `src/wasm/WasmGraphics.hpp` | `DualPingPongFramebuffer` on device handles; `GLStateSnapshot`/`GLStateGuard` became `Device::StateSnapshot` + `RenderStateGuard`; `gl_reset_state_between_pipelines()` became `reset_render_state_between_pipelines()`; the compositor is a `Renderer::Shader` + `VertexInput` + `VertexBuffer<Point>` and two samplers instead of its own compile/link code. |
| `WasmRenderLoop.cpp`, `WasmPresent.cpp` | `start_render()` state, the opaque-alpha fill and the frame capture (pixel-pack buffer + fence) on the device. |

## Pipelines

Blending, face culling, depth test and writes, colour write masks, line smoothing,
the vertex layout and the primitive topology of a draw are one immutable
`PipelineDesc`, with the program. A draw site describes its pipeline and makes it
current before drawing:

```cpp
// Mesh::Pipeline() fills in the program, the mesh's topology and its attribute layout.
Renderer::Device::SetPipeline(m_mesh.Pipeline(*shader, Renderer::Device::BlendState::Alpha()));
m_uniforms.Write(Renderer::TransformUniforms{projection, 1.0f}); // the draw's block, slot 1
m_mesh.Draw();                                                  // DrawIndexed() with its topology
```

- `IRenderDevice::CreatePipeline()` returns a `PipelineHandle` cached by
  `Device::Hash(desc)` and equality, so the same description always gives the same
  handle and a frame creates none after the first. A pipeline needs a program, and
  `DestroyProgram()` drops the program's pipelines. Ids are not reused, so a stale
  handle is unknown, never another pipeline. `Device::SetPipeline(desc)` creates or
  finds the pipeline and makes it current.
- Draws take no primitive: `Draw(first, count)`, `DrawIndexed(count)` and `DrawInstanced(first, count, instances)` use the
  current pipeline's topology. A draw without a current pipeline is skipped, with one
  `[RenderDevice] Draw() without a pipeline` warning. A program is only ever current as
  part of a pipeline: there is no `SetProgram()` (D0.5).
- On GL, `GlCommandList` records what it applied and issues only the GL calls that
  change something. `IGlInterop::InvalidateState()` drops the record. `ScopedDevice` calls it when
  it installs a device and when it hands back to a different one, because host code
  may have changed GL in between. Code that changes GL state behind the device must
  call it too.
- GL 3.3 and GLES 3.0 blend every draw buffer alike, so `GlDevice` applies
  `targets[0]`'s blend to all of them. Differing write masks use `glColorMaski` on
  desktop GL; on GLES every buffer gets the first target's mask.
- `Clear(mask, colour)` writes every channel and the depth buffer, whatever the pipeline's masks
  say; the colour is an argument, not state (a pass's `LoadOp::Clear` passes its `clearColor`). `ClearColorAttachment()` takes its own write mask. Both put the pipeline's
  masks back afterwards.
- Entry points that draw (`ProjectM::RenderFrame()`, `BurnInTexture()`) hold a
  `ScopedPipelineReset`, so the host finds GL's defaults afterwards: blending off with
  (one, zero), depth writes on, no culling or line smoothing, program 0. Before
  pipelines, projectM left blending off but left the last blend function and program bound.
- Not pipeline state: the viewport, the scissor and dither (`RenderPassDesc`), and what a
  draw reads (bind groups, the vertex input, uniform buffer ranges). There is no line
  width: every line is one pixel wide, as WebGPU draws them. The vertex layout is in the
  description and its key, and on GL it is applied from there: `GlCommandList` points each
  vertex input's VAO at its buffers the first time it is drawn with a layout, and again only
  when the layout changes.

## Uniform buffers

The preset shaders' per-frame inputs are one std140 uniform block, `cbuffer _milkdrop_frame`
in `PresetShaderHeaderGlsl330.inc` (hlslparser emits `layout(std140) uniform`): `rand_frame`,
`rand_preset`, `_c0`..`_c17` (time, fps, bass/mid/treb, the blur ranges, `pm_*`, `iPass`), `_qa`..`_qh`
(q1..q32) and the 24 `rot_*` matrices, 1600 bytes. `MilkdropFrameUniforms` in `MilkdropShader.hpp` is the
same layout (a `static_assert` checks the size; every member is a vec4 or a mat3x4, so std140 adds no
padding). Keep the two in step, one declaration per line: in a cbuffer the transpiler keeps only the first
name of `float4 a, b;`.

- `MilkdropShader::LoadVariables()` fills the struct and writes it to the engine's
  `UniformRingBuffer` (`EngineContext::UniformRing()`, owned by `ProjectM`): each draw gets its own
  range at `UniformBufferOffsetAlignment()`, which is WebGPU's dynamic-offset model. The ring is one
  64 KiB buffer that wraps across frames; ranges of one frame never overlap, and a frame that needs
  more grows it once. Nothing is allocated per frame. `ProjectM::RenderFrame()` starts each frame on
  it. A write with the same bytes as the previous one of the frame gets that write's range back: the
  per-instance draws of shapes and waves rewrite one constant block hundreds of times.
- Drawing objects write through a `UniformBlockWriter` member: inside an engine it uses the engine's
  ring; outside any engine (the WASM compositor, tests that draw with renderer objects directly) a
  4 KiB ring of its own, created on first use and released with the object, like its programs. The
  process device cannot hold a ring: it is not tied to one GL context (each WASM host has its own,
  and GPU tests make one per test). A ring nobody starts frames on wraps instead of growing.
- Device: `CreateBuffer({BufferKind::Uniform, bytes, usage}, data)`, `WriteBuffer()` (queue-ordered, like
  `queue.writeBuffer()`) and `ICommandList::BindUniformBuffer(slot, buffer, offset, size)` or a bind
  group's buffer ranges. GLSL 3.30 and ESSL 3.00 cannot say `layout(binding = n)`, so the program's
  `BindGroupLayoutDesc` lists its blocks and `GlDevice` binds them after every link
  (`Shader::SetUniformBlockBinding()` adds one to the layout of later compiles). There is no
  `SetUniform()`, `UniformLocation()` or `BindUniformBlock()` on the interface (D0.5): a value
  reaches a shader in a block or not at all.
  `IGlInterop::ResetPipelineState()` unbinds the slots it bound.
- An assignment to a block member (`q25 = ...;` in shader code) needs a local copy, because block
  members are read-only in GLSL; hlslparser makes the same copy it makes for a plain uniform.
- Cached transpiled GLSL without the block (from an older engine) is transpiled again.

### The built-in shaders' blocks

Every other value a built-in program reads is a member of a std140 block too, so no shader has
default-block uniforms left but its samplers (which texture unit a `sampler2D` reads; on WebGPU a
bind group entry). `Renderer/UniformBlocks.hpp` lists them:

| Block | Slot | C++ | Read by |
|---|---|---|---|
| `_milkdrop_frame` | 0 | `MilkdropFrameUniforms` | preset warp and composite shaders |
| `_pm_transform` | 1 | `TransformUniforms` | textured and untextured draws: shapes, waves, borders, filters, darken center, video echo |
| `_pm_copy` | 1 | `CopyUniforms` | `CopyTexture`'s shader path (both stages) |
| `_pm_motion_vectors` | 1 | `MotionVectorUniforms` | motion vectors with `lines=classic` |
| `_pm_line` | 1 | `LineUniforms` | `LineRenderer` and the motion vectors drawn with it (both stages) |
| `_pm_warp` | 1 | `WarpUniforms` | the warp mesh's vertex shader (default and preset warp) and the default warp fragment shader (`u_flipMainTex`) |
| `_pm_blur` | 1 | `BlurUniforms` | both blur programs (`_c0`..`_c3`, `_c5`, `_c6`, `flipVertical`) |
| `_pm_transition` | 1 | `TransitionUniforms` | the transition shader header (the old uniform names are its members) |
| `_pm_flash_limiter` | 1 | `FlashLimiterUniforms` | the flash limiter's state and mix passes |
| `_pm_sprite` | 1 | `SpriteUniforms` | user sprites |
| `_pm_compositor` | 1 | `CompositorUniforms` | the WASM host's dual-FBO compositor |
| `_pm_per_pixel` | 2 | `PerPixelUniforms` | the GPU per-pixel path's generated code (`GPU_PERPIXEL_EVAL.md`) |
| `_pm_texsize` | 3 | `TexSizeUniforms` (one `vec4` a member) | preset warp and composite shaders: their `texsize_<name>` inputs |

- `_pm_texsize` is the one block whose members depend on the shader: the transpiler
  (`ShaderTranspiler::TexSizeBlock()`) writes `cbuffer _pm_texsize` with one `float4 texsize_<name>`
  per texture the shader asks the size of, sorted by name, so member *n* is at offset 16*n*.
  `MilkdropShader` reads the members back from the linked GLSL (`TexSizeBlockMembers()`) and gives
  each cached bind group a small uniform buffer with the sizes, bound on slot 3. A shader that reads
  no `texsize_*` has no block. Cached GLSL from before the block (a plain `uniform vec4 texsize_*`)
  is transpiled again. The WGSL path emits the same block as a `var<uniform>`.
- Slot 0 is the preset's per-frame block, slot 1 the draw's own block, slot 2 the per-pixel block;
  no program reads two blocks from one slot. A block two stages of one program declare is
  declared identically in both.
- `Shader` binds every registry block a program declares to its slot after each link, so callers
  do not call `SetUniformBlockBinding()` for them.
- A draw writes its block with `m_uniforms.Write(block)` right before it draws, or before a run of
  draws that share it (the flash limiter's state and mix passes, a shape's instances). The slot
  binding is not pipeline state: it stays until the next block is written to that slot, so a draw
  must not rely on a block written by someone else.
- The structs' `static_assert`s pin the std140 offsets; `UniformBlockLayoutTest` (GPU) records every
  built-in block of every program an engine links while it draws all of them, on both copy and blur
  paths, and compares each member's offset, the block size and its slot with the struct. A block no
  program declared fails it, so a renamed one cannot go unchecked.
- These structs are also what the built-in shaders' WGSL declares ([The WebGPU backend](#the-webgpu-backend)):
  each struct is already a WGSL uniform-address-space layout (vec3 at 16-byte alignment, a `mat4`
  as four columns, `ivec4` as `vec4i`).

## Bind groups

A `BindGroupDesc` lists textures (unit, target, texture, sampler) and uniform buffer ranges, optionally
with a dynamic offset. `IRenderDevice::CreateBindGroup()` makes an immutable group and
`ICommandList::SetBindGroup(group, dynamicOffsets)` makes it current.

- `MilkdropShader` binds its draw's resources as one group: the main texture, `sampler_lastpass`,
  the blur levels, the preset's own textures, in the unit order they always had, and the frame block at
  its ring offset. It keeps up to four groups keyed by the textures and their sizes; the main texture
  alternates between two, so a preset creates its groups in its first frames and reuses them after. The
  `_pm_texsize` buffer is written when a group is created, not on every draw; sampler units come from the
  program's layout ([No GL shape](#no-gl-shape)). A relink drops the groups and their buffers.
- Every other draw (blur, copies, transitions, the flash limiter, shapes, sprites, motion vectors,
  video echo, the WASM compositor) sets a transient group: `SetBindGroup(BindGroupDesc, offsets)`, for
  textures that change from frame to frame. `Texture::Binding(unit, sampler)` makes an entry.
- On GL, `SetBindGroup()` skips a texture or sampler a unit already holds. The command list follows unit
  bindings and forgets them on `IGlInterop::InvalidateState()`, on texture uploads (which rebind the active unit), and
  when a texture or sampler is deleted (GL unbinds it, and may give its name to the next texture).
  `IGlInterop::ResetPipelineState()`, at the end of every frame, unbinds the textures and samplers of every unit a
  group used since the last reset.

## Render passes

`BeginRenderPass(RenderPassDesc)` / `EndRenderPass()`. The pass's colour targets are its target's
attachments (a render target is an attachment set; a WebGPU backend turns it into `colorAttachments`),
with a `LoadOp`, a `StoreOp` and a label. Every draw and clear is inside a pass and passes do not nest.
Inside a pass the target and its attachments are fixed, and copies, blits and readbacks are not allowed:
they are encoder commands on WebGPU.

- Code that renders elsewhere in the middle of its caller's pass (the extra shader passes, transition
  pass 0) holds a `ScopedPassInterruption`: it ends the open pass (`CurrentRenderPass()`) and begins
  `Resumed()`, the same pass with `LoadOp::Load`, when it is done. On WebGPU that is ending the pass
  encoder and beginning one that loads.
- `Framebuffer::BeginRenderPass(index, label, binding, viewport)` issues the same GL binds as `Bind()`
  (`ReadDraw`) or `BindDraw()` (`Draw`). `Preset::FramebufferPass()` replaced `BindFramebuffer()`, and the
  flash limiter's frame is `FlashLimiter::FramePass()`.
- With validation on, the tracker reports **pass violations** once each, as
  `[RenderDevice] Pass violation: ...`: a draw or clear outside a pass, a copy, blit or readback inside one,
  a pass begun inside another, a change of the draw target or of its attachments while one is open, and a
  frame that ends inside one (`PassViolationCount()`, `PassViolationMessages()`, `PassCount()`). The
  `RenderPassValidation` ctest renders `presets/tests` with transitions on both render paths and fails on
  any; the whole corpus has none.

## No GL shape

Phase D0 (#396) took the parts of the interface that only made sense on GL out of it. They were
what a `WgpuDevice` could not implement as they stood: WebGPU has no active texture unit, no bind
points, no vertex array objects and no capability switches. Each is now said the way WebGPU says
it, and `GlDevice` turns that back into GL.

| GL shape (removed) | Now |
|---|---|
| `BeginCompileProgram(vs, fs)`, `ShadingLanguageVersionString()` | `BeginCompileProgram(program, ShaderModuleDesc)`: one `ShaderSource` per language (`Glsl330`, `GlslEs300`, `Wgsl`) plus a `BindGroupLayoutDesc`. The device compiles the source in its own language (`IRenderDevice::ShadingLanguage()`); a module without one fails to link, saying so. `Shader::CompileProgram(vs, fs, layout)` builds a module from GLSL. |
| `SetUniformInt(sampler, unit)` after each link (17 sites) | The layout's `AddTexture(name, unit, target)`: `GlDevice` sets each sampler's unit once, after the link. WebGPU reads it as the group layout's binding. |
| `SetActiveTextureUnit()`, `BindTexture()`, `BindSampler()`, `Texture::Bind()`, `Sampler::Bind()`, `TextureSamplerDescriptor::Bind()` | Bind groups only (`SetBindGroup()`); `Texture::Binding()`, `TextureSamplerDescriptor::Binding()`. `Sampler` is immutable. |
| `SetBoundTextureFilter()` / `Wrap()` / `MaxAnisotropy()`, `SetSamplerFilter()` / `Wrap()` | A sampler per mode (`CreateSampler(SamplerDesc)`), chosen when the group is built. |
| `CreateBuffer()` + `BindBuffer()` + `UploadBoundBuffer()`, `CreateUniformBuffer()`, `ReadBoundBuffer()` | `CreateBuffer(BufferDesc, data)`, `UpdateBuffer()` (new size), `WriteBuffer()`, `ReadBuffer(buffer, offset, bytes, out)`. On GL they use the copy-write and copy-read bind points, so no binding the renderer or a host uses changes; an index buffer is created inside a scratch VAO, because WebGL 2 types a buffer on its first bind. |
| `ReadPixels()` into a bound pack buffer | `ReadPixelsToBuffer(area, buffer, offset)`. |
| `CreateVertexArray()`, `BindVertexArray()`, `SetVertexAttributeLayout()`, `SetVertexAttributeEnabled()` | `CreateVertexInput(VertexInputDesc)` (vertex buffers by slot, an index buffer) and `SetVertexInput()`; the attributes are `PipelineDesc::vertexLayout` (`VertexLayout::AddBuffer(location, components, stride, offset)`, slot = location). A draw needs a vertex input; one with no buffers serves `gl_VertexID` draws. |
| `CopyToBoundTexture()`, `Blit()` between bound targets | `CopyRenderTargetToTexture(source, attachment, area, texture)` and `Blit(source, attachment, rect, destination, rect, filter)`, on handles. A blit ignores the scissor, as a WebGPU copy has none. `Preset::OutputRenderTarget()` replaced `BindOutputForRead()`. |
| `SetEnabled(ScissorTest)`, `SetScissor()`, `SetEnabled(Dither)`, `SetEnabled(FramebufferSrgb)` | `RenderPassDesc::scissor` (none: the test is off) and `RenderPassDesc::dither`. sRGB encoding was only for the `ENABLE_SRGB_FRAMEBUFFER` build, which is gone ("Formats" below). |
| `SetLineWidth()` | Removed. Every call set 1, GL's default, which `Apply()` restores when the state is unknown. |

`IGlInterop::CaptureState()` / `RestoreState()` still read and write the host's scissor, active unit
and unit 0's texture directly: that is the host's state, which projectM puts back, not something it
draws with.

### No bound state (D0.5)

D0 left a few calls whose meaning depended on what an earlier call had bound: the render target
being drawn or read, the current program for a uniform, a constant vertex attribute, the clear
colour, and the host's GL state on the command list. D0.5 (#398's prerequisite) took them out, each
bit-identical, so every remaining `ICommandList` call says what it uses (the pass encoder's own
pipeline, bind groups and vertex input aside, as on WebGPU).

| Bound state (removed) | Now |
|---|---|
| `BindRenderTarget()` + `AttachTexture()` + `SetDrawBuffers()` + `CheckRenderTarget()`, `BoundRenderTarget()` | A render target is an attachment set: `CreateRenderTarget(RenderTargetDesc)` (colour slots, depth, stencil; a label), `UpdateRenderTarget(target, desc)` to re-specify, `ValidateRenderTarget(target)` for completeness. A pass names its target (`RenderPassDesc::target`) and draws to every colour attachment it has: fragment output n writes colour slot n, and the output of an empty slot is dropped (`GL_NONE`, a null WebGPU attachment); `HandBackRenderTarget()` gives a host its framebuffer back through `IGlInterop`. |
| `SetReadBuffer()` before a read | `ReadPixels()`, `ReadPixelsToBuffer()`, `CopyRenderTargetToTexture()` and `Blit()` take the source target and its attachment. `ReadPixels()` into memory stays (the flash limiter's tests and the WASM host's frame capture use it); it is outside passes like every readback. |
| `SetProgram()`, `SetUniform()`, `UniformLocation()`, `AttributeLocation()`, `ValidateProgram()`, `BindUniformBlock(program, name, slot)`; `Shader::Bind()` / `Unbind()` / `SetUniform*()`; `TextureSamplerDescriptor::SetSizeUniforms()` | Uniform blocks only ([The built-in shaders' blocks](#the-built-in-shaders-blocks)); the preset shaders' `texsize_*` are the `_pm_texsize` block (slot 3), written once per bind group. A program is current only through a pipeline. |
| `SetConstantVertexAttribute()` (a draw's colour, 6 sites) | `Mesh::SetConstantColor()`: a one-element colour buffer read with `VertexStepMode::Instance` (`VertexLayout::AddInstanceBuffer()`, a WebGPU `stepMode: "instance"` buffer; `glVertexAttribDivisor(1)` on GL). The layout and its step modes are part of the pipeline key. |
| `SetClearColor()` | `Clear(mask, colour)`; `RenderPassDesc::clearColor` for a pass's `LoadOp::Clear`. |
| `CaptureState()`, `RestoreState()`, `InvalidateState()`, `ResetPipelineState()`, `SetNicestQualityHints()` on `ICommandList` | `IGlInterop`, from `IRenderDevice::GlInterop()` (nullptr on another backend): the WASM host's `RenderStateGuard`, `reset_render_state_between_pipelines()` and `start_render()`, `ScopedDevice` and `ScopedPipelineReset` reach them there and skip them when there is no GL. |

`SetViewport()` / `Viewport()` stay: they are the pass encoder's viewport (`setViewport()` on WebGPU),
set by `BeginRenderPass()` or inside a pass.

### What a module's layout reproduces

Units used to be set by hand at every site, and some sites never set theirs. A sampler uniform nobody
set reads unit 0, so the layouts keep those quirks where pixels depend on them:

- `MilkdropShader` lays out the main samplers, `sampler_lastpass`, `sampler_blur1`..`K` (K: the
  shader's own `maxBlurLevelRequired`) and the user textures in the order the units were handed out.
  A unit whose texture or sampler did not resolve, or a blur level above the preset's cap, was never
  set: its group entry repeats unit 0's binding. A short random alias (`sampler_randNN`) was never set
  either, and is laid out on unit 0.
- The warp passes sample unit 0 as the main texture with the per-pixel sampler (clamp or repeat after
  the preset's `wrap`), whatever the shader's own main sampler says: `PerPixelMesh` overrode unit 0
  after the shader bound it, and passes that binding as the group's unit 0.

### The shape gate

`scripts/check_gl_shape.sh` (run by `cpp_format_gate.yml`, next to the seam gate) fails when a file
under `src/libprojectM` or `src/wasm`, outside `Renderer/Device/Gl/` and `Renderer/Platform/`, calls one
of the removed names (`GL_SHAPE_NAMES` in the script: `BindTexture(`, `SetActiveTextureUnit(`,
`BindBuffer(`, `BindVertexArray(`, `SetScissor(`, `SetLineWidth(`, `SetUniformInt(`, and D0.5's
`AttachTexture(`, `SetDrawBuffers(`, `SetReadBuffer(`, `SetUniform*(`, `UniformLocation(`,
`SetProgram(`, `SetConstantVertexAttribute(`, `SetClearColor(`, ...) or names `Capability::`.
`IGlInterop`'s calls (`CaptureState(`, `RestoreState(`, `ResetPipelineState(`, `BindRenderTarget(`, ...)
fail the same way outside `GL_INTEROP_FILES_RE`: `RenderDevice.hpp/.cpp` and the WASM host's
`WasmGraphics.hpp`, `WasmDualFbo.cpp` and `WasmRenderLoop.cpp`. Comments are ignored. Adding a name
back to the interface would compile; the gate is what stops it.

### Checked

D0 is bit-identical: `scripts/render_hash_corpus.sh` on both builds gives the same 2048 hashes (the
corpora in four variants: default paths, copy paths, CPU per-pixel, soft cuts), the WASM goldens match
(30 frames, maximum channel delta 0), and the hazard inventory over 512 presets finds no feedback hazard,
no pass violation and no GL error. On the WASM side the
host's own scissor and dither are gone: the canvas passes set theirs, and the compositor dithers only
with the RGBA8 fallback, as `start_render()` did.

D0.5 is bit-identical too, step by step: the same 2080 corpus hashes before and after each step (the
one preset that differs between two runs of the same build, `presets/weeks/pair up gnothing knew
nz.milk`, aside), WASM goldens with maximum channel delta 0, `tests/wasm-smoke/link-flags/` unchanged,
and the unit suite, `PresetCompat`, `RenderPassValidation` and the WGSL generator tests green.

## Formats

The preset's own images have the format `RenderContext::feedbackFormat` names: `RGBA8` (allocated as unsized `RGBA`, as
always) or `RGBA16F`. `MilkdropPreset` picks it when it loads, from the engine's setting
(`projectm_set_feedback_precision()`), the preset's `// feedback: 8bit` line and `IRenderDevice::CanRenderTo(RGBA16F)`,
and it stays for the preset's life. `Renderer/FeedbackFormat.hpp` maps it to texture formats; an object that owns such
an image takes the format from there, never from a compile-time switch.
[`EMSCRIPTEN.md` "Feedback precision"](EMSCRIPTEN.md#feedback-precision) says what the setting does and where it is.

- `CanRenderTo(format)` is a fact about the device: `GlDevice` completes a 4x4 target once per format, WebGPU always
  renders to `RGBA16F`.
- Every shader that writes such an image saturates its output (`Saturated()` in the built-in GLSL, `_prjm_unorm()` in
  transpiled code; NaN becomes 0, as in an 8-bit target). What is blended on top can still leave 0..1, so
  `SaturateImage` draws one full-screen quad with `BlendState::Minimum()` over a float image before it is read.
- A finished frame leaves the preset in 0..1 on every format, so what follows (transitions, sprites, the flash limiter,
  the host) does not know the difference.

**The compile-time options.** `ENABLE_HDR_RENDERING` used to promise `RGBA16F` framebuffers and tone mapping, but no
texture was ever allocated that way. It now only makes 16 bits the default of the setting above. `ENABLE_HDR_P3` and
`ENABLE_SRGB_FRAMEBUFFER` are gone, and CMake warns about them. A P3 or HDR picture needs a surface that is one: that is
`projectm_webgpu_present_hdr()` and [`EMSCRIPTEN.md` "HDR output"](EMSCRIPTEN.md#hdr-output). sRGB framebuffers would
decode what presets write as if it were linear, but Milkdrop blends, blurs and feeds back encoded values, so the
option could only have changed how presets look.

## Render graph

`Renderer::RenderGraph` is the frame declared as passes with the targets they read and write. It is
built every frame and compiled and executed at once:

```cpp
graph.Reset();
const auto previous = graph.Import("previous frame", m_framebuffer.Target(m_previousFrameBuffer));
const auto passTarget = graph.CreateTransient("warp pass target A", {width, height, TextureFormat::RGBA});
auto warp = [&](RenderGraph::PassContext& context) { /* draws; context.Transient(passTarget) */ };
graph.AddPass("warp", {.target = current, .viewport = viewport, .reads = {previous}, .writes = {passTarget}}, warp);
if (graph.Compile())
{
    graph.Execute(commands);
}
```

- **Resources** are imported (persistent: the preset framebuffers, the host's target) or transient (from
  its first pass to its last, contents undefined at the first). `Resource{}` in a read or write list means
  "none", for targets a frame may not have.
- **Passes** are `Render` (the graph begins and ends a render pass on its target around the function,
  with `StoreOp::Discard` at a transient's last use) or `Encoder` (copies and blits, or a helper that runs
  its own render passes).
- `Compile()` rejects a frame that reads a transient before anything wrote it, or a render pass that
  samples its own target, and then gives each transient a target from the graph's pool: transients whose
  lifetimes do not overlap share one. Targets of a size no transient asks for any more (a resize) are
  dropped. `Describe()` lists the passes; `GetStats()` counts transients and the targets they use.
- Nothing allocates per frame once the pool holds what a preset needs: passes and resources are fixed
  arrays (`MaxPasses`, `MaxResources`), names are static strings, and pass functions are non-owning
  references to callables that outlive `Execute()`.

The frames:

- `MilkdropPreset::RenderFrame()`: motion vectors, flip main (custom warp shaders only), attach the
  motion-vector u/v, warp, detach, the blur (prepare, begin, one pass per level, end), shapes and waves,
  flip for the composite, composite, flip back (presets without a composite shader). The warp and
  composite extra passes (#229) take their ping-pong targets from the graph as transients, so the two
  chains share two targets instead of owning four.
- `ProjectM::RenderFrame()`: the transitioning and the active preset's frames, present (transition,
  blit or transparency copy, and the flash limiter), user sprites. The present step runs its own passes.
- **Variants** of a frame are different declarations: `BlurTexture::AddPasses()` declares the direct
  levels or the copy-path levels (`PROJECTM_BLUR_COPY_PATH`, `?blurPath=copy`), and the preset frame
  sets `CopyTexture`'s path (`PROJECTM_COPY_SHADER_PATH`, `?copyPath=shader`) when it declares its flips.

## Equivalence

Phase A's acceptance is "golden images and PresetCompat unchanged". It was checked
three ways:

- A native hash harness rendered every preset in `presets/tests/`, `presets/custom/`
  and `presets/weeks/` (501 presets, hashing three frames each). It also ran
  scenarios: soft transitions, a hard cut, resize, user sprites with burn-in,
  transparency, the flash limiter, and a blur-capped preset. It used the default path,
  `PROJECTM_COPY_SHADER_PATH=1 PROJECTM_BLUR_COPY_PATH=1`, and
  `PROJECTM_PER_PIXEL_EVAL=cpu`, against the library before and after. Every frame
  hash matched.
- The WASM golden-image harness (`tests/wasm-smoke/golden_images.mjs`) captured the
  bundle before and after, and the captures were compared.
- `ctest`: `PresetCompat`, the GPU per-pixel tests, the flash-limiter and colour-output
  tests.

Phase B1's steps are checked the same way, against `main`:

- The native harness, extended to 506 presets (six frames each) plus 16 scenarios,
  including two engines in one process. It now calls `projectm_set_deterministic_seed()`
  before creating any engine. Without that, 31 of 522 jobs differed between two runs of
  the same library: noise textures and the time keeper draw their seeds when an engine
  is created, before a per-engine seed can apply.
- Pipelines (with the per-frame allocation fixes before them): every hash identical
  in all three render-path variants. The WASM goldens: 26 frames, maximum channel
  delta 0.

B1.3 to B2 were checked with `scripts/render_hash_corpus.sh <projectm-render> <out>`, which renders
every preset of `presets/tests`, `presets/custom` and `presets/weeks` (508) in four variants: the default
paths, the copy paths, CPU per-pixel, and a soft cut from each preset to the next (`projectm-render
--then`), 2032 renders. Compare two runs with `diff`. `projectm-render` seeds the process default first
(`projectm_set_deterministic_seed()`); before it did, 79 of 1524 renders differed between two runs of the
same build.

- Uniform buffers (B1.3): 486 of 509 presets render bit-identically to `main`. The other 23 (all in
  `presets/weeks`) differ in at most 0.5% of pixels, most by 1 to 4 of 255, more where a feedback preset
  amplifies it. That difference comes from llvmpipe, not from the values: feeding the same struct to the
  same shaders through plain uniforms reproduces `main` exactly. llvmpipe compiles a read from a uniform
  block differently from a read of a default-block uniform. The WASM goldens were unchanged.
- Render passes (B1.5): identical to B1.3, except on the blur copy path, where B1.5 fixes a bug: on the
  first frame and after a resize, resizing the scratch framebuffer left FBO 0 bound, the blur restored
  that, and the frame's shapes and waves went to the default framebuffer. B1.3 with only that fix gives
  B1.5's pixels for every copy-path render. The hazard inventory still finds no feedback hazards, and
  there are no pass violations.
- Bind groups (B1.4) and the render graph (B2): every render identical to the step before. Sharing the
  extra-pass targets was also checked on a preset with both warp and composite extra passes.
- The built-in shaders' blocks (Phase C): all 2032 renders identical to the step before. Unlike B1.3, no
  preset changed: llvmpipe compiles these reads the same way from a block as from the default block.
  One render of the baseline run (`presets/weeks/pair up gnothing knew nz.milk`, default paths)
  differed once and matched on every rerun of both builds, a nondeterminism of that preset under a
  loaded parallel run, not of this change.

Keeping it bit-identical meant keeping GL quirks. One example: `Framebuffer`
still lists depth and stencil attachments in `glDrawBuffers`. Fix such quirks in
a change of their own, with the golden images updated deliberately.

## Validation: feedback hazards

Sampling a texture in the pass that renders to it is undefined on GL. On WebGPU it
is a validation error. `ResourceStateTracker` finds these on the GL backend now, so
the WebGPU port does not discover them one preset at a time.

- Off by default. `PROJECTM_DEVICE_VALIDATION=1` starts every device (the process-wide
  one and each engine's) with it on; `IRenderDevice::Validation().SetEnabled(true)` turns it on at runtime.
- It follows draw-target attachments, 2D/3D texture bindings per unit and each
  program's sampler-uniform-to-unit assignment. On every draw it checks whether a
  unit the current program samples holds a texture attached to the draw target.
  It also flags blits and `CopyRenderTargetToTexture()` that read the texture they write.
  A texture bound on a unit nothing samples is not a hazard.
- `scripts/hazard_inventory.sh <projectm-render> <out-dir> [preset-dir...]` renders every
  preset in `presets/tests`, `presets/custom` and `presets/weeks` with validation on and
  writes `hazards.json` / `hazards.md` (distinct hazards per preset, grouped by kind).
  `hazard_inventory.yml` runs it on every PR and on `main` and uploads the result as the
  `hazard-inventory` artifact. It reports and does not gate; `HAZARD_FAIL_ON_HAZARD=1`
  makes it fail on any hazard.
- Each hazard is counted (`HazardCount()`). Each distinct one is logged once at
  warning level as `[RenderDevice] Feedback hazard: ...` and kept in
  `HazardMessages()` (up to 32).
- It also records each texture's last `ResourceState` (`RenderTarget`,
  `ShaderResource`, `CopySource`, `CopyDestination`), which a WebGPU backend needs
  for its usage flags.
- Limits: a program linked while validation was off is not checked, because sampler
  locations are read at link time. The tracker is not thread-safe, so enable it only
  while one thread renders.

## The WebGPU backend

`-DENABLE_WEBGPU=ON` adds a second backend next to the GL one (Phase D, #416): `WgpuDevice` and
`WgpuCommandList` in `Renderer/Device/Wgpu/`, written against `webgpu_cpp.h`. In the browser that is
Emscripten's `emdawnwebgpu` port, in a bundle of its own: [`EMSCRIPTEN.md` "The webgpu
flavor"](EMSCRIPTEN.md#the-webgpu-flavor). Natively it is Dawn, built from a pinned revision:

```sh
scripts/fetch_dawn.sh ~/dawn-install
cmake -S . -B build -DENABLE_WEBGPU=ON -DCMAKE_PREFIX_PATH=$HOME/dawn-install
```

**GPU timing.** `WgpuContext` can time a frame's render passes with timestamp queries where the
device has the `timestamp-query` feature (its own device asks for it; a host's has to):
`BeginTimedFrame()` makes `BeginPass()` and the context's own blit and clear passes write two
timestamps each into a query set of 256 passes, and `EndTimedFrame()` resolves it, submits and maps
the copy. The result (`FrameTimes()`: milliseconds per `Perf::GpuStage`, by the stage each pass was
opened in) arrives a frame or more later; a frame is skipped while all four read buffers are still
out. It is on the context and not on `IRenderDevice`, like presenting: a host brackets its frame with
`projectm_webgpu_gpu_timing_begin_frame()` / `_end_frame()`, and GL hosts keep their own timer
queries. Copies between passes are not timed. See [`PERFORMANCE.md` "GPU timing"](PERFORMANCE.md#gpu-timing).

Everything the engine has for it is under `#ifdef PROJECTM_WEBGPU`, so a build without the option is
what it was. A host creates a context and instances on it with `projectM-4/render_webgpu.h`;
`projectm_create()` still makes GL instances, and both kinds can live in one process.

| File | What it holds |
|---|---|
| `WgpuContext` | What a GL context is to `GlDevice`: the `wgpu::Device` and queue, every resource by id, the commands recorded and not yet submitted, the buffer pool, the pipeline, layout and bind group caches, the utility pipelines (blit, present, fill) and the lost flag. Devices share it. |
| `WgpuDevice`, `WgpuCommandList` | The two interfaces, on a context. |
| `WgslInterface` | The bindings of a WGSL module, read from its text, and which attributes and slots they are. |
| `BuiltinShaders`, `Shaders/*.wgsl` | The built-in shaders in WGSL, found by the hash of their GLSL. |
| `WgpuCanvas` | Emscripten only: a context on the `GPUDevice` the page stored on a canvas, and the canvas's own configure (8-bit, or 16-bit float for [HDR output](EMSCRIPTEN.md#hdr-output)) and present. |
| `WgpuEnums` | Device enums to `wgpu::`, texture formats and the conversions uploads need. |

**How the interface maps.** A `PipelineDesc` becomes a `wgpu::RenderPipeline` per target format,
cached by the same hash as on GL. Bind groups: 0 the fragment stage's uniform blocks (the binding is
the slot), 1 its textures (`2k` the texture, `2k + 1` the sampler), 2 the vertex stage's blocks, 3 its
textures. Blocks are bound with dynamic offsets into the uniform ring; a block nobody bound reads
zeros, as on GL. A `RenderPassDesc` is one `BeginRenderPass()`. A fence is
`queue.OnSubmittedWorkDone()`, and the readback ring's pixel-pack buffers are `CopyTextureToBuffer()`
plus `MapAsync()`.

**Y.** There is one flip, in `projectm_webgpu_present()` and `projectm_webgpu_present_hdr()`, which are one draw. Clip-space y is negated in every vertex
stage and the front face is turned with it, so row 0 of every image is GL's bottom row, and
`@builtin(position)`, `dpdy()`, texture coordinates, copies and readbacks agree with GL without the
rest of the renderer knowing. `PerfGpuStageRenderTest` pins where the engine's own Y-flips fall on
both devices.

**What WebGPU does not have, and what happens instead:**

- *A default framebuffer.* A host renders into a target of the context
  (`projectm_webgpu_target_create()`) and presents that. Drawing to target 0 is skipped, with one
  warning.
- *Points larger than a pixel, line loops, triangle fans.* A vertex shader that sets `gl_PointSize`
  has a second entry point, `vs_points`, that draws each point as a square. Loops and fans are drawn
  as strips and lists with an index buffer.
- *Undefined feedback.* A draw that samples its own target would fail validation. It is skipped, with
  one warning; no preset of the corpora has one (see [Validation](#validation-feedback-hazards)).
- *Waiting, in a browser.* Natively a synchronous read waits for the GPU. With Emscripten it returns
  zeros: use `frame_readback.h`.
- *Per-pixel code on the GPU.* That is Phase E. The evaluator runs it on the CPU and the mesh is
  uploaded, as with `PROJECTM_PER_PIXEL_EVAL=cpu`.
- *Smooth lines, dithering*: ignored. Only `lines=classic` asks for smooth lines; `Renderer/LineRenderer`
  draws lines and dots as quads that look the same on every device ([EMSCRIPTEN.md](EMSCRIPTEN.md#lines)).

**The built-in shaders** have one source, the GLSL files. `scripts/generate_builtin_wgsl.py` writes
their WGSL with a pinned naga, and `wgsl_corpus.yml` fails if the committed files are not what it
writes. After a change to a built-in shader, or a new one, run it (`cargo install naga-cli --version
30.0.2 --locked`) and commit the result. [ADR 0002](adr/0002-wgsl-shader-path.md) section 7 says why.

**Tests.** The GPU suites take their device from `tests/libprojectM/TestDevice.hpp`; the `*Wgpu*` ctests
run them with `PROJECTM_TEST_DEVICE=wgpu`, where a missing Vulkan driver is a failure, not a skip.
Mesa's lavapipe (`mesa-vulkan-drivers`) is enough. `WgpuDeviceTest.cpp` compares the two devices draw by
draw. `webgpu_device.yml` runs all of it, then the whole-frame check:

```sh
cmake -S . -B build -DENABLE_WEBGPU=ON -DENABLE_GLES=ON -DENABLE_RENDER_TOOL=ON -DCMAKE_PREFIX_PATH=...
cmake --build build
scripts/check_wgpu_parity.py build/src/tools/projectm-render/projectm-render \
    --known tests/webgpu/wgpu_parity_known.txt
```

It renders each preset with `projectm-render --device gl` and `--device wgpu` and compares the frames
at three times. Its header lists what it does to make Mesa's two rasterizers follow the same rules, so
that a difference is projectM's.

## The seam gate

`scripts/check_gl_seam.sh` (run by `cpp_format_gate.yml`) fails when a file under
its `PATHS` list, outside `Renderer/Device/Gl/` and `Renderer/Platform/`, has a
direct GL call (`\bgl[A-Z]\w*\(`) or includes `Renderer/OpenGL.h` or a glad
header, or, outside `Renderer/Device/Wgpu/`, has a `wgpu*()` call or a `wgpu::` name
or includes a `webgpu/` or `dawn/` header. Comments are ignored. String literals are not,
so a log message names a GL function without its parentheses.

`PATHS` is ratcheted like `check_cpp_format.sh`: today it is `src/libprojectM` and
`src/wasm`, both clean. Before Phase A the same check found 441 lines there. Add a
directory once it is clean, never before. `src/sdl-test-ui` (a GL frontend that
owns its own context) and the tests are deliberately outside it.

## Adding to the interface

- Add the call to `ICommandList` or `IRenderDevice` in Milkdrop's terms, then
  implement it in `GlDevice`, mapping enums in `GlEnums.cpp`, and in `WgpuDevice` or
  `WgpuCommandList`, mapping them in `WgpuEnums.cpp`.
- If the call reads or writes a texture through a render target or a unit, give
  `ResourceStateTracker` a hook for it.
- Before adding a GL-only switch, ask what WebGPU would do with it. If the answer
  is "nothing", document that the backend ignores it, as `RenderPassDesc::dither` is.
  Never add a call that binds something "current" for a later call to use: say what
  is used where it is used (a handle, a bind group, a pass). `check_gl_shape.sh` lists
  the names D0 and D0.5 removed. State a host's GL code needs goes on `IGlInterop`, not
  `ICommandList`.
- New fixed-function state belongs in `PipelineDesc`, not in a `Set*()` call.
  Add it to `Device::Hash()` and to `GlCommandList::Apply()`, which applies only what
  changed.
- Tests: `tests/libprojectM/RenderDeviceTest.cpp` covers the tracker (hazards and pass
  violations) and pipeline hashing without GL, and `GlDevice` on a headless context: clear
  and readback, the pipeline cache, applied and filtered state, draws without a pipeline,
  clears against pipeline masks, capture and restore, a real feedback draw, uniform buffer
  ranges and the ring, bind groups and their binding cache, pass interruption, and D0's
  surface: shader modules (language, sampler units from the layout, a module with no
  source for the device), the pass scissor and copies that ignore it, buffers and
  readback by handle, and vertex inputs read through the pipeline's layout; and D0.5's: render
  targets as attachment sets, reads that name their source, instance-step colour buffers, and
  `IGlInterop`'s capture, restore and reset.
  `RenderGraphTest.cpp` covers the graph's validation, order and transient aliasing.
