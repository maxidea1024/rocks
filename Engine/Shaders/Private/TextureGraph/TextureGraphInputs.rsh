// 텍스처 그래프 노드 셰이더의 상수와 입력 읽기다(Docs/Design/TextureGraph.ko.md 6.4절).
//
// 입력은 결과와 같은 크기의 RGBA32F 그림이거나 색 하나다. 색 하나인 입력은 텍스처 대신 상수에 온다.
// 그림 밖은 반대쪽 끝이고, 이웃 화소 사이의 값도 CPU 계산(TexturePixels.h)과 같게 직접 섞는다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"

struct TextureGraphNodeConstants {
    // (결과 폭, 결과 높이, 계산 번호, 색 하나인 입력의 비트)다.
    uint4 pass;
    // 계산마다 뜻이 다른 값이다. 정수가 아니면 asfloat로 읽는다(TextureProgramBuilder.cpp가 쓴다).
    uint4 words0;
    uint4 words1;
    uint4 words2;
    // 색 하나인 입력의 색이다. 다른 입력의 칸은 계산이 색 설정으로 쓴다.
    float4 color0;
    float4 color1;
    float4 color2;
    float4 color3;
};

ROCKS_ROOT_CONSTANTS(TextureGraphNodeConstants, Node);

Texture2D<float4> TextureGraphInput0;
Texture2D<float4> TextureGraphInput1;
Texture2D<float4> TextureGraphInput2;
Texture2D<float4> TextureGraphInput3;

float4 LoadInput0(uint2 at) {
    return (Node.pass.w & 1u) != 0u ? Node.color0 : TextureGraphInput0.Load(int3(int2(at), 0));
}

float4 LoadInput1(uint2 at) {
    return (Node.pass.w & 2u) != 0u ? Node.color1 : TextureGraphInput1.Load(int3(int2(at), 0));
}

float4 LoadInput2(uint2 at) {
    return (Node.pass.w & 4u) != 0u ? Node.color2 : TextureGraphInput2.Load(int3(int2(at), 0));
}

float4 LoadInput3(uint2 at) {
    return (Node.pass.w & 8u) != 0u ? Node.color3 : TextureGraphInput3.Load(int3(int2(at), 0));
}

float Luminance(float4 color) {
    return dot(color.rgb, float3(0.2126, 0.7152, 0.0722));
}

float4 GrayColor(float value) {
    return float4(value, value, value, 1.0);
}

// 값의 소수 부분이다([0, 1)).
float WrapUnit(float value) {
    const float wrapped = value - floor(value);
    return wrapped >= 0.0 && wrapped < 1.0 ? wrapped : 0.0;
}

// 이어 읽는 네 화소의 자리와 섞는 비율이다.
struct WrappedTaps {
    uint2 first;
    uint2 second;
    float2 alpha;
};

WrappedTaps FindWrappedTaps(float2 uv) {
    const float2 size = float2(Node.pass.xy);
    const int2 last = int2(Node.pass.xy) - 1;
    const float2 at = float2(WrapUnit(uv.x), WrapUnit(uv.y)) * size - 0.5;
    const float2 base = floor(at);
    const int2 corner = int2(base);
    WrappedTaps taps;
    taps.first = uint2(corner.x < 0 ? last.x : min(corner.x, last.x), corner.y < 0 ? last.y : min(corner.y, last.y));
    taps.second = uint2(corner.x + 1 > last.x ? 0 : corner.x + 1, corner.y + 1 > last.y ? 0 : corner.y + 1);
    taps.alpha = at - base;
    return taps;
}

float4 SampleInput0(float2 uv) {
    const WrappedTaps taps = FindWrappedTaps(uv);
    const float4 upper = lerp(LoadInput0(taps.first), LoadInput0(uint2(taps.second.x, taps.first.y)), taps.alpha.x);
    const float4 lower = lerp(LoadInput0(uint2(taps.first.x, taps.second.y)), LoadInput0(taps.second), taps.alpha.x);
    return lerp(upper, lower, taps.alpha.y);
}

float4 SampleInput1(float2 uv) {
    const WrappedTaps taps = FindWrappedTaps(uv);
    const float4 upper = lerp(LoadInput1(taps.first), LoadInput1(uint2(taps.second.x, taps.first.y)), taps.alpha.x);
    const float4 lower = lerp(LoadInput1(uint2(taps.first.x, taps.second.y)), LoadInput1(taps.second), taps.alpha.x);
    return lerp(upper, lower, taps.alpha.y);
}

// 정수 셋을 고르게 섞은 값이다(CPU의 HashTextureCell과 비트까지 같다).
uint HashCell(uint x, uint y, uint seed) {
    uint hash = x * 0x9E3779B1u + y * 0x85EBCA77u + seed * 0xC2B2AE3Du;
    hash ^= hash >> 15u;
    hash *= 0x85EBCA77u;
    hash ^= hash >> 13u;
    hash *= 0xC2B2AE3Du;
    hash ^= hash >> 16u;
    return hash;
}

// 섞은 값을 [0, 1)로 바꾼다.
float HashToUnit(uint hash) {
    return float(hash >> 8u) * (1.0 / 16777216.0);
}
