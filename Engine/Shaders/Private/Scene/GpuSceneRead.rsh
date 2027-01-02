// GPU Scene 인스턴스 항목 읽기와 변환이다(Docs/Design/Renderer 21.5·21.7절). 정점 입력 타입(위치·
// tangent 기저)과 머티리얼 문맥 공급(PRIMITIVE 값 — 21.6.1절)이 같이 쓴다. 메시 pass 셰이더 타입만
// include한다(파라미터 layout에 View·MeshPass·MeshDraw가 있다 — RendererShaderTypes.cpp).
//
// 좌표: 항목은 위치 상위(DF high) h와 local → 상대 world 3×4 행렬 M(열 셋)을 둔다. world = h + p·M,
// 카메라 상대(translated world) = (h − cameraHigh) + (p·M − cameraLow)다. 이 식은
// GpuSceneTranslatedWorldPosition 하나로만 계산한다(depth·velocity·base pass의 위치 불변 — 21.3절).
//
// 인스턴스 번호: 그리기는 늘 첫 인스턴스 0으로 내고(RenderBase 10.5절), 인스턴스 목록 시작은 루트 상수
// MeshDraw.instanceListOffset이다. 그래서 SV_InstanceID가 base instance를 포함하는지와 무관하다.
//
// 사용 예(VS):
//   const uint instanceIndex = GpuSceneInstanceIndex(instanceId);
//   const GpuSceneInstance instance = LoadGpuSceneInstance(instanceIndex);
//   const float3 translated = GpuSceneTranslatedWorldPosition(instance, localPosition);
#pragma once

#include "/Engine/Private/Math/MatrixMath.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"
#include "/Engine/Private/Scene/GpuSceneRowLink.rsh"
#include "/Engine/Private/Scene/WorldOffsetRange.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Generated/RendererShaders/MeshPassParameters.rsh"
#include "/Engine/Generated/RendererShaders/MeshDrawConstants.rsh"

// 항목 배치(float4 수·번호·표시 비트)는 C++와 공용이다. 표시 비트는 정수값 float로 담는다(비트 패턴으로
// 담으면 작은 정수가 float denormal이라 typed·texel buffer fetch가 0으로 내릴 수 있다 — 21.7절).
struct GpuSceneInstance {
    // 현재 위치 상위와 local → 상대 world 행렬의 열 셋(dot(float4(p, 1), 열 j) = world j − 상위 j)이다.
    float3 positionHigh;
    float4 localToRelative0;
    float4 localToRelative1;
    float4 localToRelative2;
    // 이전 프레임의 같은 값이다(갱신이 없으면 현재와 같다 — 4.2절).
    float3 previousPositionHigh;
    float4 previousLocalToRelative0;
    float4 previousLocalToRelative1;
    float4 previousLocalToRelative2;
    uint flags;
    // local 경계 중심·반 크기와 구 반지름(메시 에셋 bounds)이다.
    float3 localBoundsCenter;
    float3 localBoundsExtent;
    float localSphereRadius;
    // per-instance random(UE RandomID — 비 ISM은 0)이다.
    float perInstanceRandom;
    // actor world 위치 − 현재 위치 상위다(UE ActorWorldPosition).
    float3 actorOffset;
    // 최대 WPO 변위(cm, 0이면 제한 없음)와 끄기 거리의 제곱(cm², 0이면 없음)이다(Renderer 53.5절).
    float worldOffsetLimit;
    float worldOffsetDisableDistanceSquared;
    // 인스턴스 묶음 번호 + 1이다(0이면 묶음이 아니다 — Renderer 55.4절).
    uint group;
    // 스플라인 메시 값의 첫 원소 + 1이다(0이면 스플라인 메시가 아니다 — Renderer 56.3절).
    uint spline;
    // custom primitive data의 첫 원소 + 1과 지금 값의 float4 수다(값이 없으면 둘 다 0이다 — Renderer 58.3절).
    uint customData;
    uint customDataElements;
};

#if defined(GPU_SCENE_DRAWS_VIRTUAL_SHADOW)
#include "/Engine/Shared/VirtualShadowMeshLayout.h"

// 가상 그림자의 풀에 그리는 pass의 인스턴스 목록은 GPU가 만든다(Docs/Design/VirtualShadows 5.5절). 항목마다 GPU Scene 행 뒤에
// 그릴 창이 이어진다. 이 인스턴스의 항목이 있는 칸이다.
uint GpuSceneVirtualShadowItem(uint instanceId) {
    const uint slot = MeshDraw.drawFlags >> VirtualShadowMeshDrawShift;
    return sceneResources_instanceIndices[slot * VirtualShadowMeshHeadWords] +
           instanceId * VirtualShadowMeshInstanceWords;
}

// 이 그리기의 항목 하나가 그리는 인스턴스 수다. 입자만 1이 아니다. 정점 셰이더는 간접 인자를 읽지 못한다.
uint GpuSceneVirtualShadowItemInstances() {
    const uint slot = MeshDraw.drawFlags >> VirtualShadowMeshDrawShift;
    return sceneResources_instanceIndices[slot * VirtualShadowMeshHeadWords + 1u];
}
#endif

// 그리기 안 인스턴스 번호(SV_InstanceID) → GPU Scene 인스턴스 번호다. 가상 그림자의 풀에도 그리는 원문은 include하기 전에
// GPU_SCENE_DRAWS_VIRTUAL_SHADOW를 "이 그리기가 풀에 그리는가"인 식으로 정한다.
uint GpuSceneInstanceIndex(uint instanceId) {
#if defined(GPU_SCENE_DRAWS_VIRTUAL_SHADOW)
    if (GPU_SCENE_DRAWS_VIRTUAL_SHADOW) {
        return sceneResources_instanceIndices[GpuSceneVirtualShadowItem(instanceId)];
    }
#endif

    return sceneResources_instanceIndices[MeshDraw.instanceListOffset + instanceId];
}

// 표시 비트(GpuSceneInstanceFlag…)만 읽는다.
uint GpuSceneInstanceFlags(uint instanceIndex) {
    const uint base = instanceIndex * GpuSceneInstanceFloat4Count;
    return (uint)sceneResources_instanceData[base + GpuSceneCurrentPositionFloat4].w;
}

GpuSceneInstance LoadGpuSceneInstance(uint instanceIndex) {
    const uint base = instanceIndex * GpuSceneInstanceFloat4Count;
    const float4 current = sceneResources_instanceData[base + GpuSceneCurrentPositionFloat4];
    const float4 previous = sceneResources_instanceData[base + GpuScenePreviousPositionFloat4];
    const float4 boundsCenter = sceneResources_instanceData[base + GpuSceneBoundsCenterFloat4];
    const float4 boundsExtent = sceneResources_instanceData[base + GpuSceneBoundsExtentFloat4];
    const float4 actor = sceneResources_instanceData[base + GpuSceneActorFloat4];
    const float4 worldOffset = sceneResources_instanceData[base + GpuSceneWorldOffsetFloat4];
    GpuSceneInstance instance;
    instance.positionHigh = current.xyz;
    instance.flags = (uint)current.w;
    instance.localToRelative0 = sceneResources_instanceData[base + GpuSceneCurrentMatrixFloat4];
    instance.localToRelative1 = sceneResources_instanceData[base + GpuSceneCurrentMatrixFloat4 + 1u];
    instance.localToRelative2 = sceneResources_instanceData[base + GpuSceneCurrentMatrixFloat4 + 2u];
    instance.previousPositionHigh = previous.xyz;
    instance.localSphereRadius = previous.w;
    instance.previousLocalToRelative0 = sceneResources_instanceData[base + GpuScenePreviousMatrixFloat4];
    instance.previousLocalToRelative1 = sceneResources_instanceData[base + GpuScenePreviousMatrixFloat4 + 1u];
    instance.previousLocalToRelative2 = sceneResources_instanceData[base + GpuScenePreviousMatrixFloat4 + 2u];
    instance.localBoundsCenter = boundsCenter.xyz;
    instance.perInstanceRandom = boundsCenter.w;
    instance.localBoundsExtent = boundsExtent.xyz;
    instance.actorOffset = actor.xyz;
    instance.worldOffsetLimit = worldOffset.x;
    instance.worldOffsetDisableDistanceSquared = worldOffset.y;
    instance.group = GpuSceneGroupLink(boundsExtent.w);
    instance.spline = GpuSceneSplineLink(boundsExtent.w);
    instance.customData = (uint)sceneResources_instanceData[base + GpuSceneBoundsPadFloat4].w;
    instance.customDataElements = (instance.flags >> GpuSceneInstanceCustomDataShift) & GpuSceneInstanceCustomDataMask;
    return instance;
}

// 라이트맵 행의 값이다(30.6.3절 RS7e1).
struct GpuSceneLightmap {
    // 인스턴스에 라이트맵이 있는가다(거짓이면 나머지는 0이다).
    bool present;
    // 고품질(HQ) 인코딩인가다(거짓이면 LQ).
    bool highQuality;
    // atlas에 하늘 가림이 있는가다(거짓이면 가림이 없다).
    bool hasSkyOcclusion;
    uint shadowChannelBits;
    float4 coordinateScaleBias;
    float4 scale[2];
    float4 add[2];
    float4 invUniformPenumbraSize;
};

// 인스턴스의 라이트맵 행 번호 + 1이다(0이면 라이트맵이 없다). 라이트맵 행은 인스턴스 행의 바로 다음이다.
uint GpuSceneLightmapRowPlusOne(uint instanceIndex) {
    return (GpuSceneInstanceFlags(instanceIndex) & GpuSceneInstanceFlagLightmap) != 0u ? instanceIndex + 2u : 0u;
}

// 인스턴스의 메시 라이트맵 UV 채널이다(라이트맵이 없으면 0).
uint GpuSceneLightmapTexCoordIndex(uint instanceIndex) {
    const uint rowPlusOne = GpuSceneLightmapRowPlusOne(instanceIndex);
    uint texCoordIndex = 0u;
    if (rowPlusOne != 0u) {
        const uint base = (rowPlusOne - 1u) * GpuSceneInstanceFloat4Count;
        texCoordIndex = (uint)sceneResources_instanceData[base + GpuSceneLightmapMeshFloat4].x;
    }

    return texCoordIndex;
}

// 인스턴스의 라이트맵 자료다(UE GetLightmapData).
GpuSceneLightmap LoadGpuSceneLightmap(uint instanceIndex) {
    GpuSceneLightmap lightmap = (GpuSceneLightmap)0;
    const uint rowPlusOne = GpuSceneLightmapRowPlusOne(instanceIndex);
    if (rowPlusOne != 0u) {
        const uint base = (rowPlusOne - 1u) * GpuSceneInstanceFloat4Count;
        lightmap.present = true;
        const uint header = (uint)sceneResources_instanceData[base + GpuSceneLightmapHeaderFloat4].x;
        lightmap.shadowChannelBits = header & GpuSceneLightmapShadowChannelMask;
        lightmap.highQuality = (header & GpuSceneLightmapHighQualityBit) != 0u;
        lightmap.hasSkyOcclusion = (header & GpuSceneLightmapSkyOcclusionBit) != 0u;
        lightmap.coordinateScaleBias = sceneResources_instanceData[base + GpuSceneLightmapCoordinateFloat4];
        lightmap.scale[0] = sceneResources_instanceData[base + GpuSceneLightmapScaleFloat4];
        lightmap.scale[1] = sceneResources_instanceData[base + GpuSceneLightmapScaleFloat4 + 1u];
        lightmap.add[0] = sceneResources_instanceData[base + GpuSceneLightmapAddFloat4];
        lightmap.add[1] = sceneResources_instanceData[base + GpuSceneLightmapAddFloat4 + 1u];
        lightmap.invUniformPenumbraSize = sceneResources_instanceData[base + GpuSceneLightmapPenumbraFloat4];
    }

    return lightmap;
}

// 밀도 보기가 읽는 라이트맵 자리다(Ignis 14.19.3절). 쓰는 atlas가 없으면 굽기 전 해상도로 정한다.
struct GpuSceneLightmapTexels {
    // 라이트맵을 받는 물체인가다(거짓이면 나머지는 0이다).
    bool present;
    // 메시의 라이트맵 UV 채널이다.
    uint texCoordIndex;
    // 메시 UV → texel의 배율(xy)과 시작(zw)이다.
    float4 scaleBias;
    // 쓰는 atlas가 있는가다. 있으면 그 번호와 크기(texel), 없으면 물체의 texel 상태다(Ignis 14.19.6절).
    bool hasAtlas;
    uint atlasIndex;
    uint2 atlasSize;
    uint objectMark;
};

GpuSceneLightmapTexels LoadGpuSceneLightmapTexels(uint instanceIndex) {
    GpuSceneLightmapTexels texels = (GpuSceneLightmapTexels)0;
    const uint flags = GpuSceneInstanceFlags(instanceIndex);
    const uint base = (instanceIndex + 1u) * GpuSceneInstanceFloat4Count;
    if ((flags & (GpuSceneInstanceFlagLightmap | GpuSceneInstanceFlagUnbuiltLightmap)) != 0u) {
        const uint2 mesh = (uint2)sceneResources_instanceData[base + GpuSceneLightmapMeshFloat4].xy;
        texels.present = true;
        texels.texCoordIndex = mesh.x;
        texels.scaleBias = sceneResources_instanceData[base + GpuSceneLightmapCoordinateFloat4];
        if ((flags & GpuSceneInstanceFlagLightmap) != 0u) {
            const float2 atlasSize = sceneResources_instanceData[base + GpuSceneLightmapHeaderFloat4].yz;
            texels.scaleBias *= atlasSize.xyxy;
            texels.hasAtlas = true;
            texels.atlasIndex = mesh.y;
            texels.atlasSize = (uint2)atlasSize;
        } else {
            texels.objectMark = mesh.y;
        }
    }

    return texels;
}

// 편집 Wireframe 색(sRGB 0–1 — Renderer 42.5c절 RN6c)이다. actor float4 w의 정수값 float
// r + g·256 + b·65536을 푼다.
float3 GpuSceneWireframeColorSrgb(uint instanceIndex) {
    const uint packed =
        (uint)sceneResources_instanceData[instanceIndex * GpuSceneInstanceFloat4Count + GpuSceneActorFloat4].w;
    const uint3 bytes = uint3(packed % GpuSceneWireframeGreenScale,
                              (packed / GpuSceneWireframeGreenScale) % GpuSceneWireframeGreenScale,
                              packed / GpuSceneWireframeBlueScale);
    return float3(bytes) / 255.0;
}

// 행렬식 부호(±1)다.
float GpuSceneDeterminantSign(GpuSceneInstance instance) {
    return (instance.flags & GpuSceneInstanceFlagNegativeDeterminant) != 0u ? -1.0 : 1.0;
}

// local → world 선형 부분(3×3, 행 = local 축의 world 상)이다(현재·이전).
float3x3 GpuSceneLocalToWorldLinear(GpuSceneInstance instance) {
    return float3x3(instance.localToRelative0.x, instance.localToRelative1.x, instance.localToRelative2.x,
                    instance.localToRelative0.y, instance.localToRelative1.y, instance.localToRelative2.y,
                    instance.localToRelative0.z, instance.localToRelative1.z, instance.localToRelative2.z);
}

float3x3 GpuScenePreviousLocalToWorldLinear(GpuSceneInstance instance) {
    return float3x3(instance.previousLocalToRelative0.x, instance.previousLocalToRelative1.x,
                    instance.previousLocalToRelative2.x, instance.previousLocalToRelative0.y,
                    instance.previousLocalToRelative1.y, instance.previousLocalToRelative2.y,
                    instance.previousLocalToRelative0.z, instance.previousLocalToRelative1.z,
                    instance.previousLocalToRelative2.z);
}

// local 원점의 상대 world 위치(M의 평행 이동 — world 원점 = 상위 + 이 값)다(현재·이전).
float3 GpuSceneRelativeOrigin(GpuSceneInstance instance) {
    return float3(instance.localToRelative0.w, instance.localToRelative1.w, instance.localToRelative2.w);
}

float3 GpuScenePreviousRelativeOrigin(GpuSceneInstance instance) {
    return float3(instance.previousLocalToRelative0.w, instance.previousLocalToRelative1.w,
                  instance.previousLocalToRelative2.w);
}

// p·M(상대 world)이다. 위치 불변을 위해 precise다.
float3 GpuSceneRelativePosition(float4 column0, float4 column1, float4 column2, float3 localPosition) {
    precise const float4 homogeneous = float4(localPosition, 1.0);
    precise const float3 relative =
        float3(dot(homogeneous, column0), dot(homogeneous, column1), dot(homogeneous, column2));
    return relative;
}

// 카메라 상대 위치(cm)다(21.5절 공용 함수 — 위치는 이 함수로만 만든다).
float3 GpuSceneTranslatedWorldPosition(GpuSceneInstance instance, float3 localPosition) {
    precise const float3 relative = GpuSceneRelativePosition(
        instance.localToRelative0, instance.localToRelative1, instance.localToRelative2, localPosition);
    precise const float3 translated =
        (instance.positionHigh - cameraPositionHigh) + (relative - cameraPositionLow);
    return translated;
}

// WPO를 평가하는가다(Renderer 53.5절 FU5, UE ShouldEnableWorldPositionOffset): 인스턴스가 켜 두었고
// 카메라에서 bounds 중심까지가 끄기 거리보다 가깝다. 가상 그림자의 맵이 정하면(rangeSquared가 0보다 크면) 카메라 대신 그
// 값과 견준다(Docs/Design/VirtualShadows 9.7절). 머티리얼의 "늘 평가"는 부르는 쪽이 본다.
bool GpuSceneEvaluatesWorldOffset(GpuSceneInstance instance, float rangeSquared) {
    const float3 center = GpuSceneTranslatedWorldPosition(instance, instance.localBoundsCenter);
    const bool withinDistance = instance.worldOffsetDisableDistanceSquared <= 0.0 ||
                      dot(center, center) < instance.worldOffsetDisableDistanceSquared;
    const bool evaluates =
        rangeSquared > 0.0 ? !WorldOffsetStopsInRange(instance.worldOffsetDisableDistanceSquared, rangeSquared)
                           : withinDistance;
    return evaluates && (instance.flags & GpuSceneInstanceFlagWorldOffsetOff) == 0u;
}

// 최대 변위로 자른 WPO다(UE ClampWorldPositionOffset — 성분마다).
float3 GpuSceneClampWorldOffset(GpuSceneInstance instance, float3 offset) {
    const float limit = instance.worldOffsetLimit;
    return limit > 0.0 ? clamp(offset, float3(-limit, -limit, -limit), float3(limit, limit, limit)) : offset;
}

// 이전 프레임 카메라 상대 위치(이전 변환·이전 카메라)다.
float3 GpuScenePreviousTranslatedWorldPosition(GpuSceneInstance instance, float3 localPosition) {
    precise const float3 relative =
        GpuSceneRelativePosition(instance.previousLocalToRelative0, instance.previousLocalToRelative1,
                                 instance.previousLocalToRelative2, localPosition);
    precise const float3 translated =
        (instance.previousPositionHigh - prevCameraPositionHigh) + (relative - prevCameraPositionLow);
    return translated;
}

// actor 위치의 이전 프레임 값(상대 world)이다: actor의 local 좌표를 이전 변환으로 옮긴다(UE
// MaterialTemplate.ush:1460–1462). 정점 입력 타입이 머티리얼 정점 문맥의 이전 actor 위치를 채울 때
// 쓴다.
float3 GpuScenePreviousActorRelative(GpuSceneInstance instance) {
    const float3 actorLocal = mul(instance.actorOffset - GpuSceneRelativeOrigin(instance),
                                  InverseMatrix3x3(GpuSceneLocalToWorldLinear(instance)));
    return GpuSceneRelativePosition(instance.previousLocalToRelative0, instance.previousLocalToRelative1,
                                    instance.previousLocalToRelative2, actorLocal);
}

// 카메라 상대 위치 → clip(jitter 포함)이다. SV_Position 출력은 이 값을 precise로 받는다.
float4 GpuSceneClipPosition(float3 translatedWorldPosition) {
    precise const float4 clip = mul(float4(translatedWorldPosition, 1.0), translatedWorldToClip);
    return clip;
}

// local → world 3×3에서 축마다 scale을 뺀 행렬이다(행을 정규화 — UE CalcTangentToWorldNoScale의
// LocalToWorld × InvNonUniformScale, LocalVertexFactory.ush:600–608). 법선·tangent를 이 행렬로 바꾼다(UE와
// 같다 — 비균일 scale의 법선을 역전치로 바꾸지 않는다, 21.5절).
float3x3 GpuSceneLocalToWorldNoScale(float3x3 localToWorld3x3) {
    return float3x3(normalize(localToWorld3x3[0]), normalize(localToWorld3x3[1]), normalize(localToWorld3x3[2]));
}
