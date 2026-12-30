// 머티리얼이 내는 closure 여럿의 값이다(Docs/Design/LayeredSurface 8.9절). 생성 원문의
// EvaluateMaterialLayeredClosures가 채우고 LayeredSurfaceFromClosures.rsh가 화소 데이터로 묶는다. 칸 이름은
// 번역기의 slot 이름(MaterialCompiler LayeredSurfaceSlots.h)과 같다.
//
// 배열 크기 정의(MATERIAL_LAYERED_*)는 생성 원문이 이 파일보다 먼저 낸다. closure를 내지 않은 머티리얼은 이 파일이
// 비어 있다.
#pragma once

#include "/Engine/Private/Layered/LayeredOperators.rsh"

#if defined(MATERIAL_LAYERED_CLOSURES)
struct LayeredMaterialClosure {
    float3 diffuseAlbedo;
    float3 f0;
    float3 f90;
    float roughness;
    float anisotropy;
    float phaseAnisotropy;
    // 바닥 closure의 산란 MFP(cm — wrap이면 두께 1 m 기준)와, 위층이 부피가 될 때의 MFP(cm — thickness 기준)다.
    float3 meanFreePath;
    float3 volumeMeanFreePath;
    float scatterRadius;
    // 행 / 255다.
    float scatterProfile;
    float3 emissive;
    float hazeRoughness;
    float hazeWeight;
    float fuzzRoughness;
    float fuzzAmount;
    float3 fuzzColor;
    float thickness;
    // parameter blending으로 접힌 무게다(접지 않았으면 1).
    float coverage;
    // 단순 clear coat 아래층의 법선(world)이다.
    float3 bottomNormal;
    // 글린트(12.2절)의 비율, UV와 그 화면 미분이다. MATERIAL_LAYERED_GLINT에 있는 closure만 채운다.
    float glintDensity;
    float2 glintUv;
    float2 glintUvDx;
    float2 glintUvDy;
    // specular profile(12.3절)의 행 / 255다. MATERIAL_LAYERED_SPECULAR_PROFILE에 있는 closure만 채운다.
    float specularProfile;
    // LayeredScatter* 종류다.
    uint scatter;
    bool hasF90;
    bool hasHaze;
    bool simpleClearCoat;
    bool hasFuzz;
    bool hasAnisotropy;
};

struct LayeredMaterialClosures {
    LayeredMaterialClosure items[MATERIAL_LAYERED_CLOSURES];
    // 공유 기저다. closure의 기저 번호는 MATERIAL_LAYERED_BASIS_INDICES(closure마다 2 bit)다.
    float3 normals[MATERIAL_LAYERED_BASES];
    float3 tangents[MATERIAL_LAYERED_BASES];
    // 연산 번호마다의 가로 비율이나 무게다.
    float operands[MATERIAL_LAYERED_OPERATORS];
    float ambientOcclusion;
};
#endif
