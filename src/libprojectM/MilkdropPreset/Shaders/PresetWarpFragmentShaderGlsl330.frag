in vec4 frag_COLOR;
in vec4 frag_TEXCOORD0;
in vec2 frag_TEXCOORD1;

uniform sampler2D texture_sampler;
// u_flipMainTex is set to 1 when the main texture is NOT pre-flipped (i.e. when
// the default warp path skips the pre-warp CopyTexture flip pass for performance).
// The fragment shader then flips the V sampling coordinate at no extra cost,
// while still writing the un-flipped UV to the motion-vector attachment so
// that motion arrows remain visually correct.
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

layout(location = 0) out vec4 color;
layout(location = 1) out vec2 texCoords;

// Triangular-PDF dither applied to the feedback texture write, scaled to the
// target's precision (Renderer::WarpDitherAmplitude()): it whitens the
// quantization noise of an 8-bit feedback loop, and a float one needs none.
float tpdDither(vec2 fc) {
    float r1 = fract(sin(dot(fc, vec2(12.9898, 78.233))) * 43758.5453);
    float r2 = fract(sin(dot(fc, vec2(93.989,  67.345))) * 12345.678);
    return (r1 + r2 - 1.0) * ditherAmplitude;
}

// An 8-bit target stores 0..1 and no NaN; a float one holds whatever it is given.
vec4 Saturated(vec4 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(vec4(0.0), c, greaterThan(c, vec4(0.0)));
}

void main() {
    // When the previous-frame texture is supplied un-flipped, fold the vertical
    // flip into the sample coordinate so we can skip the pre-warp CopyTexture
    // pass entirely.  frag_TEXCOORD0.xy carries the Milkdrop UV (warp-math
    // space, v increases downward); flipping .y here is equivalent to sampling
    // the same texture after a vertical mirror blit.
    vec2 sampleCoord = frag_TEXCOORD0.xy;
    if (u_flipMainTex > 0) {
        sampleCoord.y = 1.0 - sampleCoord.y;
    }

    // Sample previous frame with decay applied (decay = frag_COLOR.rgb)
    color = frag_COLOR * texture(texture_sampler, sampleCoord);

    // Dither before quantization
    color.rgb += tpdDither(gl_FragCoord.xy);

    // What feeds back stays in 0..1 on every target.
    color = Saturated(color);

    // Motion vector grid u/v coords for the next frame.
    // Always written in the un-flipped warp-UV space so motion arrows are
    // consistent regardless of whether the pre-flip pass ran.
    texCoords = frag_TEXCOORD0.xy;
}

