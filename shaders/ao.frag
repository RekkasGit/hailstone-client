#version 450
#extension GL_GOOGLE_include_directive : require

#include "ao_kernel.glsl"

// Screen-space ambient occlusion (render/vk_context.h AoView): view positions rebuilt from depth, the normal from
// the nearer neighbour on each axis, and bounded angular occlusion over a spiral of samples within `radius`.
// The spiral follows McGuire et al.'s scalable AO; a 4 x 4 ordered pattern turns it (the post pass averages it away).

layout(set = 0, binding = 0) uniform sampler2D depth_map;

layout(push_constant) uniform Push {
    vec4 projection; // tan_half_x, tan_half_y, depth terms (view depth = w / (d + z))
    vec4 params;     // radius (world units), intensity, max radius in pixels, horizon mode
} pc;

layout(location = 0) out float o_ao;

const int kSamples = 12;
const float kTurns = 7.0;
const float kTau = 6.2831853;

ivec2 g_size;

vec3 view_pos(ivec2 p) {
    float d = texelFetch(depth_map, p, 0).r;
    float z = pc.projection.w / (d + pc.projection.z);
    vec2 ndc = (vec2(p) + 0.5) / vec2(g_size) * 2.0 - 1.0;
    // The viewport is flipped: row 0 is the top of the view.
    return vec3(ndc.x * pc.projection.x * z, -ndc.y * pc.projection.y * z, -z);
}

vec3 view_pos_clamped(ivec2 p) { return view_pos(clamp(p, ivec2(0), g_size - 1)); }

float horizon(ivec2 p, vec2 step_dir, float radius, vec3 P, vec3 V, vec3 n, float bias) {
    float highest = -1.0;
    for (int i = 1; i <= 4; ++i) {
        ivec2 q = p + ivec2(round(step_dir * (float(i * i) / 16.0)));
        if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, g_size)) || all(equal(q,p))) continue;
        if (texelFetch(depth_map, q, 0).r <= 0.0) continue;
        vec3 delta = view_pos(q) - P;
        float d2 = dot(delta, delta);
        if (dot(n, delta) <= bias || d2 >= radius * radius) continue;
        float falloff = 1.0 - smoothstep(0.2, 1.0, d2 / (radius * radius));
        highest = max(highest, mix(-1.0, dot(delta, V) * inversesqrt(max(d2, 1e-8)), falloff));
    }
    return acos(clamp(highest, -1.0, 1.0));
}

float gtao(ivec2 p, vec3 P, vec3 n, float radius, float pixels, float angle, float bias) {
    vec3 V = normalize(-P);
    float open = 0.0;
    for (int i = 0; i < 3; ++i) {
        float a = (angle + kTau * float(i)) / 6.0;
        vec2 axis = vec2(cos(a), sin(a));
        vec3 S = vec3(axis.x, -axis.y, 0.0);
        vec3 T = normalize(S - V * dot(S,V));
        vec2 projected = vec2(dot(n,V), dot(n,T));
        float weight = length(projected);
        if (weight < 1e-5) continue;
        float tilt = atan(projected.y, projected.x);
        float left = horizon(p, -axis * pixels, radius, P, V, n, bias);
        float right = horizon(p, axis * pixels, radius, P, V, n, bias);
        open += weight * (ao_arc(-left, tilt) + ao_arc(right, tilt));
    }
    return clamp(open / 3.0, 0.0, 1.0);
}

void main() {
    g_size = textureSize(depth_map, 0);
    ivec2 p = ivec2(gl_FragCoord.xy);
    if (texelFetch(depth_map, p, 0).r <= 0.0) { // the sky (reverse Z: cleared to 0)
        o_ao = 1.0;
        return;
    }
    vec3 P = view_pos(p);
    vec3 dx1 = view_pos_clamped(p + ivec2(1, 0)) - P, dx0 = P - view_pos_clamped(p - ivec2(1, 0));
    vec3 dy1 = view_pos_clamped(p + ivec2(0, 1)) - P, dy0 = P - view_pos_clamped(p - ivec2(0, 1));
    vec3 dx = abs(dx1.z) < abs(dx0.z) ? dx1 : dx0;
    vec3 dy = abs(dy1.z) < abs(dy0.z) ? dy1 : dy0;
    vec3 n = normalize(cross(dy, dx));
    if (dot(n, -P) < 0.0) n = -n;

    float radius = pc.params.x;
    float r_px = min(radius / (-P.z * pc.projection.y) * 0.5 * float(g_size.y), pc.params.z);
    float fade = ao_close_fade(-P.z);
    if (r_px < 1.0 || fade <= 0.0) {
        o_ao = 1.0;
        return;
    }
    const float bayer[16] = float[](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
    float angle0 = bayer[(p.x & 3) + (p.y & 3) * 4] / 16.0 * kTau;
    // Match the world-space kernel to the pixel-radius cap at close range.
    radius = ao_kernel_radius(radius, r_px, -P.z, pc.projection.y, float(g_size.y));
    float bias = 0.002 * -P.z;
    if (pc.params.w > 0.5) {
        angle0 += (pc.params.w - 1.0) * 2.39996;
        float visible = gtao(p, P, n, radius, r_px, angle0, bias);
        o_ao = 1.0 - clamp((1.0 - visible) * pc.params.y * 0.25, 0.0, 1.0) * fade;
        return;
    }
    float sum = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        float a = (float(i) + 0.5) / float(kSamples);
        float theta = a * kTurns * kTau + angle0;
        ivec2 q = p + ivec2(round(vec2(cos(theta), sin(theta)) * (r_px * a)));
        if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, g_size))) continue;
        if (texelFetch(depth_map, q, 0).r <= 0.0) continue;
        vec3 v = view_pos(q) - P;
        sum += ao_sample(v, n, radius, bias);
    }
    o_ao = mix(1.0, ao_visibility(sum, pc.params.y, float(kSamples)), fade);
}
