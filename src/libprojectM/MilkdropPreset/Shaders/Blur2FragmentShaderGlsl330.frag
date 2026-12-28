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
    // SHORT VERTICAL PASS 2:
    #define srctexsize _c0
    #define w1 _c5.x
    #define w2 _c5.y
    #define d1 _c5.z
    #define d2 _c5.w
    #define edge_darken_c1 _c6.y
    #define edge_darken_c2 _c6.z
    #define edge_darken_c3 _c6.w
    #define w_div   _c6.x

    // note: if you just take one sample at exactly uv.xy, you get an avg of 4
    // pixels.

    // + moves blur UP, LEFT by TWO-pixel increments! (since texture is 1/2 the
    // size of blur1_ps)
    vec2 uv2 = fragment_texture.xy + srctexsize.zw*vec2(0,0);

    vec3 blur =
    (texture(texture_sampler, uv2 + vec2(0, d1 * srctexsize.w)).xyz +
    texture(texture_sampler, uv2 + vec2(0, -d1 * srctexsize.w)).xyz) *
    w1 +
    (texture(texture_sampler, uv2 + vec2(0, d2 * srctexsize.w)).xyz +
    texture(texture_sampler, uv2 + vec2(0, -d2 * srctexsize.w)).xyz) *
    w2;
    blur.xyz *= w_div;

    // tone it down at the edges (only happens on 1st X pass!)
    float t = min(min(fragment_texture.x, fragment_texture.y),
    1.0 - max(fragment_texture.x, fragment_texture.y));
    t = sqrt(t);
    t = edge_darken_c1 + edge_darken_c2 * clamp(t * edge_darken_c3, 0.0, 1.0);
    blur.xyz *= t;

    color.xyz = Saturated(vec4(blur, 1.0)).xyz;
    color.w = 1.0;
}