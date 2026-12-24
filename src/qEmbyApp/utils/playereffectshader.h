#pragma once

#include <QByteArray>
#include <QRect>
#include <QVector4D>
#include <array>

namespace PlayerEffectShader {



inline constexpr std::size_t StripCount = 48;
inline constexpr std::size_t LensOffset = 8;
using Parameters = std::array<QVector4D, LensOffset + StripCount>;
static_assert(sizeof(Parameters) == 56 * 16);
struct Draw {
    QRect clip;
    Parameters values;
};

inline constexpr char vertexGL[] = R"glsl(#version 330 core
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";




inline constexpr char body[] = R"shader(
vec4 tint(vec3 rgb, float alpha) {
    float a = alpha / 255.0;
    return vec4(rgb * a, a);
}

vec4 relief(float t) {
    vec3 lightColor = w[3].rgb;
    vec3 darkColor = w[4].rgb;
    vec4 clearColor = vec4(0.0, 0.0, 0.0, 0.0);
    float crest = w[2].w;
    float ripple = w[3].w;
    if (t < 0.22) return tint(darkColor, 40.0 * t / 0.22);
    if (t < crest) return mix(tint(darkColor, 40.0), tint(lightColor, 92.0), (t - 0.22) / (crest - 0.22));
    if (t < 0.35) return tint(lightColor, mix(92.0, 18.0, (t - crest) / (0.35 - crest)));
    if (t < 0.43) return mix(tint(lightColor, 18.0), tint(darkColor, 46.0), (t - 0.35) / 0.08);
    if (t < 0.52) return tint(darkColor, 46.0 * (0.52 - t) / 0.09);
    if (t < ripple) return tint(lightColor, 31.0 * (t - 0.52) / (ripple - 0.52));
    if (t < 0.70) return tint(lightColor, 31.0 * (0.70 - t) / (0.70 - ripple));
    return clearColor;
}

vec4 water(vec2 px) {
    float x = (px.x - w[0].x) * w[0].y;
    float coverage = clamp(min(x, 1.0 - x) * w[0].w + 0.5, 0.0, 1.0);
    float t = clamp(x, 0.0, 1.0);
    float strip = t * 48.0;
    int i = min(int(strip), 47);
    vec3 lens = w[8 + i].xyz;
    float offset = mix(lens.x, lens.y, strip - float(i)) / w[0].y;
    vec2 uv = (px - w[1].xy) * w[1].zw;
    vec2 distorted = uv + vec2(offset * w[1].z, 0.0);
    vec4 color = readBackdrop(distorted) * (w[2].z * lens.z);
    if (min(uv.x, uv.y) < 0.0 || max(uv.x, uv.y) > 1.0 || distorted.x < 0.0 || distorted.x > 1.0)
        color = vec4(0.0, 0.0, 0.0, 0.0);
    vec4 lip = relief(t) * w[2].x;
    color = lip + color * (1.0 - lip.a);
    for (int j = 0; j < 3; ++j) {
        vec4 spot = w[5 + j];
        float r = min(1.0, length((px - spot.xy) * spot.zw));
        float intensity = r < 0.43 ? mix(155.0, 48.0, r / 0.43) : 48.0 * (1.0 - r) / 0.57;
        vec4 light = tint(w[3].rgb, intensity) * (w[2].y * (j == 1 ? 0.42 : 1.0));
        color = light + color * (1.0 - light.a);
    }
    return color * coverage;
}

// The four tiles use the stationary title's physical pixel grid. Animated
// light is evaluated over the original antialiased masks, with no rescaling.
vec4 overColor(vec4 topColor, vec4 bottomColor) {
    return topColor + bottomColor * (1.0 - topColor.a);
}

vec4 titleMetal(float t, float ridge) {
    if (t < ridge - 0.14) return mix(w[5], w[4], t / (ridge - 0.14));
    if (t < ridge - 0.035) return mix(w[4], w[6], (t - ridge + 0.14) / 0.105);
    if (t < ridge) return w[6];
    if (t < ridge + 0.035) return mix(w[6], w[7], (t - ridge) / 0.035);
    return mix(w[7], w[5], (t - ridge - 0.035) / (1.0 - ridge - 0.035));
}

vec4 titleSweep(float t) {
    if (t < 0.30) return w[5] * (t / 0.30);
    if (t < 0.44) return mix(w[5], w[8], (t - 0.30) / 0.14);
    if (t < 0.57) return w[8];
    if (t < 0.65) return mix(w[8], w[9], (t - 0.57) / 0.08);
    return w[9] * ((1.0 - t) / 0.35);
}

vec4 titleInk(vec2 px) {
    vec2 uv = (px - w[0].xy) * w[1].xy * 0.5;
    vec4 color = readBackdrop(uv);
    float face = readBackdrop(uv + vec2(0.5, 0.0)).a;
    float bevel = readBackdrop(uv + vec2(0.0, 0.5)).a;
    float halo = readBackdrop(uv + vec2(0.5, 0.5)).a;
    float reflection = w[1].z;
    if (reflection > 0.0) {
        vec2 delta = (px - w[2].xy) / w[2].z + vec2(0.0, 0.5);
        float t = clamp(dot(delta, vec2(0.12, 1.0)) / 1.0144, 0.0, 1.0);
        color = overColor(titleMetal(t, w[1].w) * (face * reflection), color);
        color = overColor(w[6] * (bevel * reflection), color);
    }
    if (w[10].x > 0.0 && w[10].x < 1.0) {
        float t = 0.5 + dot(px - w[3].xy, vec2(1.0, -0.36)) / (2.2592 * w[2].w);
        color = overColor(titleSweep(clamp(t, 0.0, 1.0)) * face, color);
        float r = length(px - w[3].zw) / (w[2].w * 0.74);
        vec4 gleam = w[8] * clamp((1.0 - r) / 0.52, 0.0, 1.0);
        color = overColor(gleam * (0.32 * halo), color);
        color = overColor(gleam * bevel, color);
    }
    return color;
}

vec4 effectColor(vec2 px) {
    if (w[0].w < 0.0) return titleInk(px);
    return water(px);
}
)shader";

inline QByteArray fragmentGL()
{
    return QByteArrayLiteral(R"glsl(#version 330 core
uniform vec4 w[56];
uniform sampler2D backdrop;
out vec4 fragColor;
vec4 readBackdrop(vec2 uv) { return texture(backdrop, uv); }
)glsl") + body + QByteArrayLiteral(R"glsl(
void main() { fragColor = effectColor(vec2(gl_FragCoord.x, w[0].z - gl_FragCoord.y)); }
)glsl");
}

inline QByteArray pixelD3D()
{
    return QByteArrayLiteral(R"hlsl(
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define mix lerp
cbuffer WaveParams : register(b0) { float4 w[56]; };
Texture2D backdrop : register(t0);
SamplerState waveSampler : register(s0);
float4 readBackdrop(float2 uv) { return backdrop.SampleLevel(waveSampler, uv, 0.0); }
)hlsl") + body + QByteArrayLiteral(R"hlsl(
float4 main(float4 pos : SV_Position) : SV_Target { return effectColor(pos.xy); }
)hlsl");
}

} 
