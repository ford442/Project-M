in vec2 fragment_texture;

uniform sampler2D texture_sampler;
// _pm_blur (Renderer::BlurUniforms), the same block in every stage of both blur programs.
layout(std140) uniform _pm_blur {
    vec4 _c0; // source texsize (.xy), and inverse (.zw)
    vec4 _c1; // w1..w4
    vec4 _c2; // d1..d4
    vec4 _c3; // scale, bias, w_div
    vec4 _c5; // w1,w2,d1,d2
    vec4 _c6; // w_div, edge_darken_c1, edge_darken_c2, edge_darken_c3
    int flipVertical;
};

out vec4 color;

// An 8-bit target stores 0..1 and no NaN; a float one holds whatever it is given.
vec4 Saturated(vec4 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(vec4(0.0), c, greaterThan(c, vec4(0.0)));
}

void main(){
    // LONG HORIZ. PASS 1:
    #define srctexsize _c0
    #define w1 _c1.x
    #define w2 _c1.y
    #define w3 _c1.z
    #define w4 _c1.w
    #define d1 _c2.x
    #define d2 _c2.y
    #define d3 _c2.z
    #define d4 _c2.w
    #define fscale _c3.x
    #define fbias  _c3.y
    #define w_div  _c3.z

    // note: if you just take one sample at exactly uv.xy, you get an avg of 4
    // pixels.

    // Milkdrop adds one source pixel here to make up for Direct3D 9's half-pixel offset, which
    // samples half a target pixel up and left of the pixel center. OpenGL samples at the pixel
    // center, so adding it would move each blur level up and left instead.
    vec2 uv2 = fragment_texture.xy;

    vec3 blur =
    (texture(texture_sampler, uv2 + vec2(d1 * srctexsize.z, 0)).xyz +
    texture(texture_sampler, uv2 + vec2(-d1 * srctexsize.z, 0)).xyz) *
    w1 +
    (texture(texture_sampler, uv2 + vec2(d2 * srctexsize.z, 0)).xyz +
    texture(texture_sampler, uv2 + vec2(-d2 * srctexsize.z, 0)).xyz) *
    w2 +
    (texture(texture_sampler, uv2 + vec2(d3 * srctexsize.z, 0)).xyz +
    texture(texture_sampler, uv2 + vec2(-d3 * srctexsize.z, 0)).xyz) *
    w3 +
    (texture(texture_sampler, uv2 + vec2(d4 * srctexsize.z, 0)).xyz +
    texture(texture_sampler, uv2 + vec2(-d4 * srctexsize.z, 0)).xyz) *
    w4;

    blur.xyz *= w_div;

    blur.xyz = blur.xyz*fscale + fbias;

    color.xyz = Saturated(vec4(blur, 1.0)).xyz;
    color.w   = 1.0;
}
