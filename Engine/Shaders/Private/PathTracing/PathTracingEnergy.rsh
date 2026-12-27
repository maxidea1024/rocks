// 미세면 사이에서 여러 번 튕기며 사라진 빛을 돌려주는 식이다(Docs/Design/RayScene 12.6절, UE ShadingEnergyConservation.ush,
// Turquin 2019). GGX lobe 하나와 거친 유리의 두 가지다.
//
// include하기 전에 Shading/PreintegratedGf.rsh의 PreintegratedGfLookup이 있어야 한다.
//
// 사용 예:
//   const PathLobeEnergy lobe = PathLobeEnergyOf(f0, f90, roughness, NoV, conserves);   // 반사 × lobe.scale
//   const float albedo = PathGlassAlbedo(pathTracingGlassEnergy, NoV, roughness, eta);  // 유리 ÷ albedo
#pragma once

#include "/Engine/Shared/RaySceneLayout.h"

// 테이블의 값이 이보다 작으면 여기서 멈춘다.
static const float PathSmallestAlbedo = 0.01;

struct PathLobeEnergy {
    // 반사에 곱하는 무게다. 보존하지 않으면 1이다.
    float3 scale;
    // 이 시선에서 되비추는 빛의 비율이다. scale이 들어 있다.
    float3 albedo;
};

PathLobeEnergy PathLobeEnergyOf(float3 f0, float3 f90, float roughness, float NoV, bool conserves) {
    const float2 table = PreintegratedGfLookup(NoV, roughness);
    const float white = clamp(table.x + table.y, PathSmallestAlbedo, 1.0);
    PathLobeEnergy energy;
    energy.scale = float3(1.0, 1.0, 1.0);
    if (conserves) {
        energy.scale += f0 * ((1.0 - white) / white);
    }

    energy.albedo = energy.scale * (f0 * table.x + f90 * table.y);
    return energy;
}

// 테이블의 칸 하나다. x는 들어가는 쪽(또는 반사만의 층), y는 나가는 쪽의 알베도다.
float2 PathGlassEnergyCell(ByteAddressBuffer table, uint3 cell) {
    const uint index = (cell.z * PathGlassEnergySide + cell.y) * PathGlassEnergySide + cell.x;
    const uint packed = table.Load(index * 4u);
    return float2(uint2(packed, packed >> 16u) & 0xFFFFu) / 65535.0;
}

// 한 층에서 cos와 거칠기로 섞은 값이다.
float2 PathGlassEnergyLayer(ByteAddressBuffer table, float NoV, float roughness, uint layer) {
    const float last = float(PathGlassEnergySide - 1u);
    const float2 position = saturate(float2(sqrt(saturate(NoV)), roughness)) * last;
    const uint2 low = min(uint2(position), PathGlassEnergySide - 2u);
    const float2 part = position - float2(low);
    const float2 near = lerp(PathGlassEnergyCell(table, uint3(low, layer)),
                             PathGlassEnergyCell(table, uint3(low + uint2(1u, 0u), layer)), part.x);
    const float2 far = lerp(PathGlassEnergyCell(table, uint3(low + uint2(0u, 1u), layer)),
                            PathGlassEnergyCell(table, uint3(low + uint2(1u, 1u), layer)), part.x);
    return max(lerp(near, far, part.y), PathSmallestAlbedo);
}

// 거친 유리가 되비추고 꺾는 빛을 합친 비율이다. eta는 지나간 쪽 ÷ 온 쪽의 굴절률이다.
float PathGlassAlbedo(ByteAddressBuffer table, float NoV, float roughness, float eta) {
    const float ior = max(eta, 1.0 / eta);
    const float position =
        sqrt(saturate((ior - 1.0) / (PathGlassEnergyMaxIor - 1.0))) * float(PathGlassEnergySide - 1u);
    const uint low = min(uint(position), PathGlassEnergySide - 2u);
    const float2 albedo = lerp(PathGlassEnergyLayer(table, NoV, roughness, low),
                               PathGlassEnergyLayer(table, NoV, roughness, low + 1u), position - float(low));
    return eta >= 1.0 ? albedo.x : albedo.y;
}

// 모두 되비추는 거친 면의 알베도다. 유리판의 반사와 투과가 쓴다.
float PathMirrorAlbedo(ByteAddressBuffer table, float NoV, float roughness) {
    return PathGlassEnergyLayer(table, NoV, roughness, PathGlassEnergySide).x;
}
