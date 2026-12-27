// specular profile atlas를 읽는 식이다(Docs/Design/LayeredSurface 12.3절 — UE SubstrateEvaluation.ush
// EvaluateSpecularProfile·EvaluateSpecularProfileEnv). atlas 배치는 Shared/SpecularProfileLayout.h다. 정수 Load와
// 직접 보간으로 읽으므로 샘플러가 필요 없다.
//
// 넣기 전에 atlas 이름을 정의한다:
//   #define SPECULAR_PROFILE_ATLAS forwardLight_specularProfileAtlas
//
// 사용 예:
//   specular *= SpecularProfileLight(slab.specularProfile, NoV, NoL, VoH, NoH);
#pragma once

#include "/Engine/Shared/SpecularProfileLayout.h"

#if !defined(SPECULAR_PROFILE_ATLAS)
#error "SPECULAR_PROFILE_ATLAS must name the specular profile atlas texture"
#endif

float3 LoadSpecularProfile(int column, int row, int slice) {
    return SPECULAR_PROFILE_ATLAS.Load(int4(column, row, slice, 0)).rgb;
}

// firstRow부터 N행인 표를 bilinear clamp로 읽는다. coordinate는 0–1이다.
float3 SampleSpecularProfile(int slice, int firstRow, int resolution, float2 coordinate) {
    const float2 texel =
        clamp(coordinate * float(resolution) - 0.5, float2(0.0, 0.0), float(resolution - 1) * float2(1.0, 1.0));
    const int2 low = int2(texel);
    const int2 high = min(low + 1, int2(resolution - 1, resolution - 1));
    const float2 blend = texel - float2(low);
    const float3 top = lerp(LoadSpecularProfile(low.x, firstRow + low.y, slice),
                            LoadSpecularProfile(high.x, firstRow + low.y, slice), blend.x);
    const float3 bottom = lerp(LoadSpecularProfile(low.x, firstRow + high.y, slice),
                               LoadSpecularProfile(high.x, firstRow + high.y, slice), blend.x);
    return lerp(top, bottom, blend.y);
}

int SpecularProfileResolution() {
    uint width = 0u;
    uint height = 0u;
    uint slices = 0u;
    SPECULAR_PROFILE_ATLAS.GetDimensions(width, height, slices);
    return int(width);
}

// 행 / 255 → slice다.
int SpecularProfileSlice(float profile) {
    return int(saturate(profile) * 255.0 + 0.5);
}

// 직접광의 반사에 곱하는 색이다. 어느 두 각도를 쓰는지는 profile이 정한다.
float3 SpecularProfileLight(float profile, float NoV, float NoL, float VoH, float NoH) {
    const int slice = SpecularProfileSlice(profile);
    const int resolution = SpecularProfileResolution();
    const float format = LoadSpecularProfile(0, int(SpecularProfileTables) * resolution, slice).x;
    const bool halfVector = format > 0.5;
    return SampleSpecularProfile(slice, 0, resolution, halfVector ? float2(VoH, NoH) : float2(NoV, NoL));
}

// 환경광·반사에 곱하는 색이다. roughness는 그 lobe의 거칠기다.
float3 SpecularProfileEnvironment(float profile, float NoV, float roughness) {
    const int resolution = SpecularProfileResolution();
    return SampleSpecularProfile(SpecularProfileSlice(profile), resolution, resolution, float2(NoV, roughness));
}
