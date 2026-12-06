#version 450
// Combinador de textura, niebla, alpha test y color test de la GE de la PSP.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vCol;
layout(location = 2) in float vFog;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(push_constant) uniform PC {
    uint flags, tex_func, alpha_test, env_color, fog_color, color_test, color_ref, color_mask;
    vec4 fix_a, fix_b;
} pc;
layout(location = 0) out vec4 outCol;

vec4 rgba8(uint c) { return vec4(c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu, (c >> 24) & 0xFFu) / 255.0; }

bool cmp(uint f, uint a, uint b) {
    switch (f) {
        case 0u: return false;
        case 1u: return true;
        case 2u: return a == b;
        case 3u: return a != b;
        case 4u: return a < b;
        case 5u: return a <= b;
        case 6u: return a > b;
        default: return a >= b;
    }
}

void main() {
    vec4 c = vCol;
    if ((pc.flags & 32u) != 0u) { outCol = c; return; }   // modo clear: color del vértice tal cual
    if ((pc.flags & 1u) != 0u) {
        vec4 t = texture(tex, vUV);
        bool ta = (pc.flags & 2u) != 0u;
        vec3 env = rgba8(pc.env_color).rgb;
        vec4 o;
        switch (pc.tex_func) {
            case 0u: o = vec4(c.rgb * t.rgb, ta ? c.a * t.a : c.a); break;          // modulate
            case 1u: o = vec4(ta ? mix(c.rgb, t.rgb, t.a) : t.rgb, c.a); break;     // decal
            case 2u: o = vec4(mix(c.rgb, env, t.rgb), ta ? c.a * t.a : c.a); break; // blend
            case 3u: o = vec4(t.rgb, ta ? t.a : c.a); break;                        // replace
            default: o = vec4(c.rgb + t.rgb, ta ? c.a * t.a : c.a); break;          // add
        }
        if ((pc.flags & 4u) != 0u) o.rgb *= 2.0;
        c = clamp(o, 0.0, 1.0);
    }
    if ((pc.flags & 16u) != 0u) c.rgb = mix(rgba8(pc.fog_color).rgb, c.rgb, clamp(vFog, 0.0, 1.0));
    if ((pc.flags & 8u) != 0u) {
        uint m = (pc.alpha_test >> 16) & 0xFFu;
        uint a = uint(round(c.a * 255.0));
        if (!cmp(pc.alpha_test & 7u, a & m, ((pc.alpha_test >> 8) & 0xFFu) & m)) discard;
    }
    if ((pc.flags & 64u) != 0u) {
        uvec3 v = uvec3(round(c.rgb * 255.0));
        uint packed = v.r | (v.g << 8) | (v.b << 16);
        uint f = pc.color_test & 3u;
        bool eq = (packed & pc.color_mask) == (pc.color_ref & pc.color_mask);
        if (f == 0u || (f == 2u && !eq) || (f == 3u && eq)) discard;
    }
    if ((pc.flags & 128u) != 0u) c.rgb *= pc.fix_a.rgb;   // FIXA arbitrario (factor ONE en la mezcla)
    outCol = c;
}
