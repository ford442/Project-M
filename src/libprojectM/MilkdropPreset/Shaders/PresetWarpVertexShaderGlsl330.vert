// PerPixelGlslLowering::ComposeWarpVertexShader() replaces the marker line below with one of two
// blocks, depending on whether this preset's per_pixel_* code was compiled to GLSL
// (docs/GPU_PERPIXEL_EVAL.md):
//
//   CPU path - the warp mesh attributes the CPU evaluation loop fills in:
//       layout(location = 4) in vec4 transforms;  ... and locations 5, 6, 7.
//   GPU path - the generated prjm_per_pixel() function plus the per-frame uniforms it
//       reads and the four seed uniforms the equations start from. When some statements
//       stay on the CPU (PerPixelGlslLowering::CpuSlice), their per-vertex results arrive
//       in the same locations 4-7, declared as a_pp_cpu0..3.
//
// It must come before the #defines below, so that none of the generated identifiers
// can be caught by them.
//PRJM_PER_PIXEL_DECLARATIONS

#define pos vertex_position
#define radius rad_ang.x
#define angle rad_ang.y
#define zoom transforms.x
#define zoomExp transforms.y
#define rot transforms.z
#define warp transforms.w

#define aspectX aspect.x
#define aspectY aspect.y
#define invAspectX aspect.z
#define invAspectY aspect.w

layout(location = 0) in vec2 vertex_position;
layout(location = 3) in vec2 rad_ang;

// _pm_warp (Renderer::WarpUniforms), the same block in both stages of the default warp program.
layout(std140) uniform _pm_warp {
    mat4 vertex_transformation;
    vec4 aspect;
    vec4 warpFactors;
    vec2 texelOffset;
    float warpTime;
    float warpScaleInverse;
    float decay;
    int u_flipMainTex;
    float ditherAmplitude;
};

out vec4 frag_COLOR;
out vec4 frag_TEXCOORD0;
out vec2 frag_TEXCOORD1;

void main() {
    // Replaced with nothing on the CPU path, where transforms/warp_center/
    // warp_distance/stretch are the vertex attributes declared above, or with the
    // seed-and-evaluate block on the GPU path.
    //PRJM_PER_PIXEL_SETUP

    gl_Position = vertex_transformation * vec4(pos, 0.0, 1.0);

    float zoom2 = pow(zoom, pow(zoomExp, radius * 2.0 - 1.0));
    float zoom2Inverse = 1.0 / zoom2;

    // Initial texture coordinates, with built-in zoom factor
    float u = pos.x * aspectX * 0.5 * zoom2Inverse + 0.5;
    float v = pos.y * aspectY * 0.5 * zoom2Inverse + 0.5;

    // original UV coordinates
    vec2 uv_original = vec2(pos.x * 0.5 + 0.5 + texelOffset.x,
                            pos.y * 0.5 + 0.5 + texelOffset.y);

    // Stretch on X, Y
    u = (u - warp_center.x) / stretch.x + warp_center.x;
    v = (v - warp_center.y) / stretch.y + warp_center.y;

    // Warping
    u += warp * 0.0035 * sin(warpTime * 0.333 + warpScaleInverse * (pos.x * warpFactors.x - pos.y * warpFactors.w));
    v += warp * 0.0035 * cos(warpTime * 0.375 - warpScaleInverse * (pos.x * warpFactors.z + pos.y * warpFactors.y));
    u += warp * 0.0035 * cos(warpTime * 0.753 - warpScaleInverse * (pos.x * warpFactors.y - pos.y * warpFactors.z));
    v += warp * 0.0035 * sin(warpTime * 0.825 + warpScaleInverse * (pos.x * warpFactors.x + pos.y * warpFactors.w));

    // Rotation
    float u2 = u - warp_center.x;
    float v2 = v - warp_center.y;

    float cosRotation = cos(rot);
    float sinRotation = sin(rot);
    u = u2 * cosRotation - v2 * sinRotation + warp_center.x;
    v = u2 * sinRotation + v2 * cosRotation + warp_center.y;

    // Translation
    u -= warp_distance.x;
    v -= warp_distance.y;

    // Undo aspect ratio fix
    u = (u - 0.5) * invAspectX + 0.5;
    v = (v - 0.5) * invAspectY + 0.5;

    // Final half-texel translation
    u += texelOffset.x;
    v += texelOffset.y;

    frag_COLOR = vec4(decay, decay, decay, 1.0);
    frag_TEXCOORD0.xy = vec2(u, v);
    frag_TEXCOORD0.zw = uv_original;
    frag_TEXCOORD1 = rad_ang;
}
