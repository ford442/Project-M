#!/usr/bin/env bash
# ================================================
# check_gl_shape.sh
#
# Guards the device interface's shape (docs/RENDER_DEVICE.md "No GL shape",
# WebGPU Phase D0 of #396). check_gl_seam.sh keeps gl*() calls inside
# Renderer/Device/Gl/; this keeps GL's *model* out of the code that drives the
# device, so a WebGPU backend can implement IRenderDevice / ICommandList as
# they are:
#   - textures and samplers reach a draw only through bind groups (no active
#     texture unit, no bind-to-unit, no "bound" texture to configure or copy into),
#   - a program's sampler units and uniform block slots come from its
#     ShaderModuleDesc's BindGroupLayoutDesc (no glUniform1i on a sampler),
#   - buffers are written and read by handle (no bind points),
#   - vertex buffers reach a draw through a vertex input and the pipeline's
#     VertexLayout (no vertex array objects, no attribute pointers),
#   - scissor and dither are render-pass state, line width does not exist,
#     and no capability is switched on or off by hand,
#   - (D0.5) a pass names its render target and attachments (nothing is bound
#     for later draws), values reach a shader only through uniform blocks, a
#     whole draw's colour is an instance-step buffer, and a clear carries its
#     colour.
#
# The host-state calls of IGlInterop (RenderDevice::GlInterop(): capture,
# restore, reset or bind the GL context's own state for a host that shares
# it) are allowed only in GL_INTEROP_FILES, the device's own glue and the WASM
# host's compositor; anywhere else they fail like the names above.
#
# A file fails when, outside comments, it calls one of the names in
# GL_SHAPE_NAMES (a word on its own followed by "(") or names Capability::.
# String literals are not stripped.
#
# The GL backend (Renderer/Device/Gl/) and the platform layer
# (Renderer/Platform/) are exempt: they are where GL's model lives.
#
# Usage:
#   scripts/check_gl_shape.sh
#
# Exit codes:
#   0 - no GL-shaped device use under PATHS outside the exempt directories
#   1 - at least one offending line (listed on stderr)
# ================================================

set -euo pipefail

PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$PROJECT_ROOT"

PATHS=(
    "src/libprojectM"
    "src/wasm"
)

EXEMPT_RE='^src/libprojectM/Renderer/(Device/Gl|Platform)/|^src/libprojectM/Renderer/OpenGL\.h$'

# The calls D0 took out of the device interface (and their Renderer-side
# wrappers). Adding one back fails here before it can spread.
GL_SHAPE_NAMES=(
    # Texture units: bind groups (ICommandList::SetBindGroup) instead.
    SetActiveTextureUnit
    ActiveTextureUnit
    BindTexture
    BoundTexture2D
    BindSampler
    SetBoundTextureFilter
    SetBoundTextureWrap
    SetBoundTextureMaxAnisotropy
    SetSamplerFilter
    SetSamplerWrap
    # Copies into "the bound texture": CopyRenderTargetToTexture() on handles.
    CopyToBoundTexture
    # Sampler units set by uniform: BindGroupLayoutDesc at link time.
    SetUniformInt
    ShadingLanguageVersionString
    GetShaderLanguageVersion
    # Buffer bind points: CreateBuffer / UpdateBuffer / WriteBuffer / ReadBuffer.
    BindBuffer
    UploadBoundBuffer
    ReadBoundBuffer
    CreateUniformBuffer
    # Vertex array objects: vertex inputs + PipelineDesc::vertexLayout.
    CreateVertexArray
    DestroyVertexArray
    BindVertexArray
    SetVertexAttributeLayout
    SetVertexAttributeEnabled
    SetVertexAttributePointer
    InitializeAttributePointer
    SetEnableAttributeArray
    # Fixed-function switches: RenderPassDesc::scissor / ::dither; no line width.
    SetScissor
    SetLineWidth
    # D0.5, render targets: RenderTargetDesc (CreateRenderTarget / UpdateRenderTarget /
    # ValidateRenderTarget) and RenderPassDesc::target; reads name their source.
    AttachTexture
    SetDrawBuffers
    SetReadBuffer
    CheckRenderTarget
    # D0.5, uniforms: std140 blocks (UniformBlockWriter, bind group buffers); programs are
    # pipeline state, never "current".
    'SetUniform(Float[234]?|Float4Array|Int[234]|Mat3x4|Mat4x4)?'
    SetSizeUniforms
    UniformLocation
    AttributeLocation
    BindUniformBlock
    SetProgram
    ValidateProgram
    Unbind
    # D0.5, constant vertex attributes: Mesh::SetConstantColor (an instance-step buffer).
    SetConstantVertexAttribute
    # D0.5, clear colour as state: Clear(mask, colour) / RenderPassDesc::clearColor.
    SetClearColor
)

# IGlInterop's host-state calls (D0.5): fine through GlInterop() in these files only.
GL_INTEROP_NAMES=(
    BindRenderTarget
    BoundRenderTarget
    CaptureState
    RestoreState
    InvalidateState
    ResetPipelineState
    SetNicestQualityHints
)
GL_INTEROP_FILES_RE='^src/libprojectM/Renderer/Device/RenderDevice\.(hpp|cpp)$|^src/wasm/(WasmGraphics\.hpp|WasmDualFbo\.cpp|WasmRenderLoop\.cpp)$'

names=$(
    IFS='|'
    echo "${GL_SHAPE_NAMES[*]}"
)
CALL_RE="(^|[^A-Za-z0-9_])(${names})[[:space:]]*\\("
interop_names=$(
    IFS='|'
    echo "${GL_INTEROP_NAMES[*]}"
)
INTEROP_CALL_RE="(^|[^A-Za-z0-9_])(${interop_names})[[:space:]]*\\("
CAPABILITY_RE='(^|[^A-Za-z0-9_])Capability::'

files=()
while IFS= read -r -d '' f; do
    if [[ ! "$f" =~ $EXEMPT_RE ]]; then
        files+=("$f")
    fi
done < <(find "${PATHS[@]}" -type f \( -name '*.cpp' -o -name '*.hpp' -o -name '*.h' -o -name '*.c' -o -name '*.cc' -o -name '*.in' \) -print0 | sort -z)

if [[ ${#files[@]} -eq 0 ]]; then
    echo "check_gl_shape.sh: no C++ files found under: ${PATHS[*]}" >&2
    exit 1
fi

# Same comment stripping as check_gl_seam.sh: drops /* */ (across lines) and
# // comments, keeping line numbers.
strip_comments() {
    awk '
    {
        line = $0
        out = ""
        while (length(line) > 0) {
            if (inBlock) {
                end = index(line, "*/")
                if (end == 0) { line = ""; break }
                line = substr(line, end + 2)
                inBlock = 0
                continue
            }
            blockStart = index(line, "/*")
            lineStart = index(line, "//")
            if (lineStart > 0 && (blockStart == 0 || lineStart < blockStart)) {
                out = out substr(line, 1, lineStart - 1)
                line = ""
                break
            }
            if (blockStart > 0) {
                out = out substr(line, 1, blockStart - 1)
                line = substr(line, blockStart + 2)
                inBlock = 1
                continue
            }
            out = out line
            line = ""
        }
        print out
    }' "$1"
}

offenders=0
for f in "${files[@]}"; do
    pattern="$CALL_RE|$CAPABILITY_RE"
    if [[ ! "$f" =~ $GL_INTEROP_FILES_RE ]]; then
        pattern="$pattern|$INTEROP_CALL_RE"
    fi
    matches=$(strip_comments "$f" | grep -nE "$pattern" || true)
    if [[ -n "$matches" ]]; then
        while IFS= read -r match; do
            echo "$f:$match" >&2
        done <<<"$matches"
        offenders=1
    fi
done

if [[ "$offenders" -ne 0 ]]; then
    echo "" >&2
    echo "check_gl_shape.sh: GL-shaped device use outside Renderer/Device/Gl and Renderer/Platform." >&2
    echo "Bind textures with bind groups, give sampler units in the shader module's layout, write buffers" >&2
    echo "by handle, feed vertices through a vertex input, put scissor/dither on the render pass, name" >&2
    echo "render targets in the pass, pass values in uniform blocks, and keep IGlInterop's host-state" >&2
    echo "calls in the GL interop files;" >&2
    echo "see docs/RENDER_DEVICE.md \"No GL shape\"." >&2
    exit 1
fi

echo "GL shape OK: ${#files[@]} file(s) under ${PATHS[*]} use the device without GL's binding model."
