// 경로가 맞은 표면과, 그 표면이 산란한 결과의 구조다(Docs/Design/RayScene 10.5절). 식은 PathTracingModels.rsh(보통 표면),
// PathTracingHair.rsh, PathTracingSurface.rsh(유리와 매질)에 있다.
//
// include하기 전에 Lighting/DirectLighting.rsh를 LAYERED_SLAB_SHADING 1로 include하고 SUBSURFACE_PROFILE_ATLAS를
// 정의해야 한다. 방향은 모두 표면에서 떠나는 world 단위 벡터이고, 확률은 입체각의 것이다.
#pragma once

#include "/Engine/Private/PathTracing/PathTracingPhase.rsh"
#include "/Engine/Private/PathTracing/PathTracingSubsurface.rsh"
#include "/Engine/Private/RayTracing/RaySurface.rsh"
#include "/Engine/Private/RayTracing/RaySurfaceDetail.rsh"
#include "/Engine/Private/RayTracing/RaySurfaceTransparency.rsh"
#include "/Engine/Private/Shading/MicrofacetTerms.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 셰이딩 법선이 눈을 등지면 눈 쪽으로 이만큼 돌아온 것으로 본다.
static const float PathMinimumViewCosine = 1.0e-3;

// 표면의 식이다: 보통 표면, 속이 찬 유리와 물, 두께가 없는 유리판, 매질 안의 한 자리, 머리카락, 표면 아래를 걸은 빛이 나가는
// 자리와 행성의 땅, 볼륨 조명을 받는 반투명.
static const uint PathModelSurface = 0u;
static const uint PathModelSolidGlass = 1u;
static const uint PathModelThinGlass = 2u;
static const uint PathModelMedium = 3u;
static const uint PathModelHair = 4u;
static const uint PathModelExit = 5u;
static const uint PathModelVolumetric = 6u;

// 광선이 표면에 닿은 모습이다.
struct PathView {
    // 광선이 온 쪽을 보는 면 법선과, 그쪽을 보는 방향이다.
    float3 geometryNormal;
    float3 toViewer;
    bool frontFace;
};

struct PathSurface {
    // PathModel* 가운데 하나다.
    uint model;
    // 광선이 온 쪽을 보는 면 법선과 셰이딩 법선이다. 머리카락의 셰이딩 법선은 접선이다.
    float3 geometryNormal;
    float3 normal;
    float3 toViewer;
    float NoV;
    float roughness;
    float alpha;
    float3 diffuse;
    // 반사의 F0이다. 유리판은 판이 되비추는 비율이다.
    float3 f0;
    // 반대쪽으로 비쳐 나오는 색이다. 굴절하는 유리판은 판을 지나는 비율이다.
    float3 transmission;
    // 유리판을 지난 빛의 거칠기다.
    float transmittedRoughness;
    // 거친 면이 잃는 빛을 돌려주려고 반사(속이 찬 유리는 굴절도)와, 유리판을 지난 빛에 곱하는 값이다(12.6절).
    float3 specularScale;
    float transmittedScale;
    // 확산과 비쳐 나오는 빛, 표면 아래를 걷는 빛에서 반사가 되비춘 몫을 빼고 남는 비율이다.
    float diffuseKept;
    // 지나간 쪽 ÷ 온 쪽의 굴절률이다. 속이 찬 유리만 쓴다.
    float eta;
    // 매질의 위상 함수다.
    PathPhase phase;
    // 뒤에 있는 광원의 빛도 받는다.
    bool transmits;
    // 그림자 광선이 안개와 대기를 지난다(유리나 물 안이 아니다). 비추는 pass가 채운다.
    bool seesVolumes;
    // 이 자리에 닿은 경로가 구름을 본다(13.9절). 비추는 pass가 채운다.
    bool seesClouds;
    // 볼륨의 자리이고, 국소 광원의 빛을 광선 위에서 이미 더했다(13.10절). 비추는 pass가 채운다.
    bool segmentLit;
    // 볼륨 조명을 받는 반투명이 법선 쪽의 빛을 더 받는 정도다. 0이면 모든 방향에서 고르게, 2면 확산면처럼 받는다(13.11절).
    float directionality;
    // Raster의 직접광 식이 읽는 값이다. 보통 표면과 머리카락만 채운다.
    ShadingParameters shading;
    SubsurfaceProfileLobes profileLobes;
    // 확산과 바닥 반사의 법선이다. clear coat만 normal과 다를 수 있다.
    float3 baseNormal;
    // 확산 말고 잔털이 되비추는 색의 어림이다.
    float3 fuzz;
    // lobe마다 고를 비율이다. 합은 1이고, 빛을 내보내지 않는 표면은 모두 0이다. second는 흐린 광택, clear coat, profile의
    // 둘째 lobe다.
    float diffuseShare;
    float specularShare;
    float secondShare;
    float transmissionShare;
    float secondRoughness;
    // 표면 아래를 걸을 몫과 그것을 고를 비율이다(12.5.1절). 비율은 diffuseShare에 들어 있다.
    PathSubsurface subsurface;
    float subsurfaceShare;
    // BRDF에 곱하는 비율과 무게, 뒤의 빛에 곱하는 색이다(10.13.2·12.4절). 불투명한 표면은 1, 1, 0이다.
    float coverage;
    float3 weight;
    float3 transparency;
    // 튕기지 않고 그대로 지나갈 확률이다.
    float passing;
};

// BRDF × cos와, 이 방향을 고를 확률이다.
struct PathScattering {
    float3 diffuse;
    float3 specular;
    float pdf;
};

struct PathDirection {
    bool valid;
    // 유리를 지나갔다. 튕김이지만 카메라 광선의 성질을 지킨다.
    bool refracted;
    // 고른 lobe의 종류다(RayPathScatter*). refracted면 뜻이 없다.
    uint scatter;
    float3 direction;
    // 고른 lobe의 거칠기다.
    float roughness;
};

float LargestPathComponent(float3 value) {
    return max(value.x, max(value.y, value.z));
}

bool PathSurfaceScatters(PathSurface surface) {
    const float shares =
        surface.diffuseShare + surface.specularShare + surface.secondShare + surface.transmissionShare;
    return surface.coverage * LargestPathComponent(surface.weight) * shares > 0.0;
}

// 크기가 없고 밝기가 1인 광원 하나다. 이것을 받은 직접광 식의 값이 BRDF × cos다. normal은 area의 cos를 만드는 법선이다.
ForwardAreaLight PathUnitLight(float3 normal, float3 direction) {
    ForwardAreaLight area;
    area.falloff = 1.0;
    area.NoL = saturate(dot(normal, direction));
    area.diffuseL = direction;
    area.specularL = direction;
    area.sphereSinAlpha = 0.0;
    area.sphereSinAlphaSoft = 0.0;
    area.lineCosSubtended = 1.0;
    area.isRect = false;
    area.rect = EmptyRectLightRect();
    area.roughDiffuseWeight = 1.0;
    area.falloffColor = float3(1.0, 1.0, 1.0);
#if MERGE_LIGHTING_CALL_SITES
    area.rectSpecular0 = float3(0.0, 0.0, 0.0);
    area.rectSpecular1 = float3(0.0, 0.0, 0.0);
#endif
    return area;
}

// 눈을 보는 법선과 방향, 1인 배율들을 채운다. 나머지는 0이다.
PathSurface OrientPathSurface(RaySurface stored, PathView view, float roughness) {
    PathSurface surface = (PathSurface)0;
    surface.geometryNormal = view.geometryNormal;
    surface.normal = dot(stored.normal, view.geometryNormal) < 0.0 ? -stored.normal : stored.normal;
    // 고르기와 확률이 같은 방향을 봐야 하므로 여기서 한 번만 고친다.
    const float missing = max(PathMinimumViewCosine - dot(surface.normal, view.toViewer), 0.0);
    surface.toViewer = normalize(view.toViewer + surface.normal * missing);
    surface.NoV = clamp(dot(surface.normal, surface.toViewer), PathMinimumViewCosine * 0.5, 1.0);
    surface.roughness = max(roughness, MinimumGgxRoughness);
    surface.alpha = RoughnessToAlpha(surface.roughness);
    surface.baseNormal = surface.normal;
    surface.weight = float3(1.0, 1.0, 1.0);
    surface.specularScale = float3(1.0, 1.0, 1.0);
    surface.transmittedScale = 1.0;
    surface.diffuseKept = 1.0;
    return surface;
}
