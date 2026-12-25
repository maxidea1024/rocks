// 장면 거리장의 표 읽기와 표본이다(Docs/Design/Renderer 37.5b절 — UE DistanceFieldLightingShared.ush·
// MeshDistanceFieldCommon.ush). CPU 짝은 Renderer/MeshDistanceFieldSampling.h다.
//
// include하기 전에 파라미터 묶음이 아래 이름의 자원을 선언해야 한다:
//   Buffer<float4> distanceFieldObjects;       객체 표(DistanceFieldObjectFloat4Count칸씩)
//   Buffer<float4> distanceFieldAssets;        에셋 표(DistanceFieldAssetFloat4Count칸씩)
//   Buffer<uint> distanceFieldIndirection;     칸 값(atlas brick 번호 또는 DistanceFieldEmptyBrick)
//   Texture3D<float> distanceFieldAtlas;       brick(샘플러 distanceFieldAtlasSampler는 bilinear clamp)
//
// 공간 이름: "상자 공간"은 거리장 상자의 중심이 원점이고 가장 긴 반 크기가 1이다. "상대 world"는 객체의
// centerHigh가 원점인 world(cm)다.
//
// 사용 예:
//   const DistanceFieldObject object = LoadDistanceFieldObject(index);
//   const float3 position = DistanceFieldRelativePosition(object, worldHigh, worldLow);
//   const float distance = DistanceToObjectSurface(object, position, maxDistance);
#pragma once

#include "/Engine/Private/DistanceField/DistanceFieldObjectBounds.rsh"
#include "/Engine/Shared/DistanceFieldSceneLayout.h"

// 거친 mip의 거리가 이 비율보다 표면에 가까우면 더 고운 mip을 읽는다(UE).
static const float DistanceFieldFinerMipBand = 0.25;

// 에셋의 mip 하나다. mip 번호는 거친 것부터 센다.
struct DistanceFieldMip {
    // 축마다의 칸 수와, 칸 값 표에서의 시작이다.
    uint3 cells;
    uint indirectionStart;
    // 상자 공간 위치 → 칸 좌표다.
    float3 volumeToCellScale;
    float3 volumeToCellAdd;
    // 상자 공간의 부호화 폭이다.
    float maxEncodedDistance;
    // 에셋에 올라온 mip 수다(0이면 표면을 모른다).
    uint residentMips;
};

struct DistanceFieldObject {
    float3 centerHigh;
    float3 centerLow;
    uint flags;
    // 경계 구 반지름과 world AABB 반 크기다.
    float boundsRadius;
    float3 boundsExtent;
    // GPU Scene 행이다(없으면 −1).
    int sceneRow;
    // 열마다의 변환이다(결과 j = dot(열 j, float4(위치, 1))).
    float4 worldToVolume[3];
    float4 volumeToWorld[3];
    // 상자 공간 반 크기와, 표면을 넓히는 거리(상자 공간)다.
    float3 volumeExtent;
    float surfaceExpand;
    // 삼각형이 거의 양면인 메시다(안과 밖을 가르지 않는다).
    bool mostlyTwoSided;
    // 최소·최대 그리기 거리의 제곱이다.
    float2 drawDistanceSquared;
    uint asset;
    // 이 거리(cm) 안의 자기 표면은 그림자를 드리우지 않는다.
    float selfShadowBias;
    // 상자 공간 → world의 축 배율과 그 최솟값이다.
    float3 volumeToWorldScale;
    float volumeScale;
};

DistanceFieldObject LoadDistanceFieldObject(uint index) {
    const uint base = index * DistanceFieldObjectFloat4Count;
    const float4 centerHigh = distanceFieldObjects.Load(base + DistanceFieldObjectCenterHigh);
    const float4 centerLow = distanceFieldObjects.Load(base + DistanceFieldObjectCenterLow);
    const float4 extent = distanceFieldObjects.Load(base + DistanceFieldObjectExtent);
    const float4 volumeExtent = distanceFieldObjects.Load(base + DistanceFieldObjectVolumeExtent);
    const float4 drawDistance = distanceFieldObjects.Load(base + DistanceFieldObjectDrawDistance);
    const float4 volumeScale = distanceFieldObjects.Load(base + DistanceFieldObjectVolumeScale);
    DistanceFieldObject object;
    object.centerHigh = centerHigh.xyz;
    object.centerLow = centerLow.xyz;
    object.flags = uint(centerHigh.w);
    object.boundsRadius = centerLow.w;
    object.boundsExtent = extent.xyz;
    object.sceneRow = int(extent.w);
    object.worldToVolume[0] = distanceFieldObjects.Load(base + DistanceFieldObjectWorldToVolume);
    object.worldToVolume[1] = distanceFieldObjects.Load(base + DistanceFieldObjectWorldToVolume + 1u);
    object.worldToVolume[2] = distanceFieldObjects.Load(base + DistanceFieldObjectWorldToVolume + 2u);
    object.volumeToWorld[0] = distanceFieldObjects.Load(base + DistanceFieldObjectVolumeToWorld);
    object.volumeToWorld[1] = distanceFieldObjects.Load(base + DistanceFieldObjectVolumeToWorld + 1u);
    object.volumeToWorld[2] = distanceFieldObjects.Load(base + DistanceFieldObjectVolumeToWorld + 2u);
    object.volumeExtent = volumeExtent.xyz;
    object.surfaceExpand = abs(volumeExtent.w);
    object.mostlyTwoSided = volumeExtent.w < 0.0;
    object.drawDistanceSquared = drawDistance.xy;
    object.asset = uint(drawDistance.z);
    object.selfShadowBias = drawDistance.w;
    object.volumeToWorldScale = volumeScale.xyz;
    object.volumeScale = volumeScale.w;
    return object;
}

// 에셋의 mip이다(coarseIndex 0이 가장 거칠다). 올라오지 않은 mip의 칸 수는 0이다.
DistanceFieldMip LoadDistanceFieldMip(uint asset, uint coarseIndex) {
    const uint base = asset * DistanceFieldAssetFloat4Count + coarseIndex * DistanceFieldAssetMipFloat4Count;
    const float4 cells = distanceFieldAssets.Load(base + DistanceFieldAssetMipCells);
    const float4 scale = distanceFieldAssets.Load(base + DistanceFieldAssetMipScale);
    const float4 add = distanceFieldAssets.Load(base + DistanceFieldAssetMipAdd);
    DistanceFieldMip mip;
    mip.cells = uint3(cells.xyz);
    mip.residentMips = uint(cells.w);
    mip.volumeToCellScale = scale.xyz;
    mip.indirectionStart = uint(scale.w);
    mip.volumeToCellAdd = add.xyz;
    mip.maxEncodedDistance = add.w;
    return mip;
}

// 두 float로 나눈 world 위치를 객체의 상대 world로 옮긴다.
float3 DistanceFieldRelativePosition(DistanceFieldObject object, float3 worldHigh, float3 worldLow) {
    return (worldHigh - object.centerHigh) + worldLow;
}

float3 DistanceFieldTransformPosition(float4 columns[3], float3 position) {
    const float4 value = float4(position, 1.0);
    return float3(dot(columns[0], value), dot(columns[1], value), dot(columns[2], value));
}

// mip 하나의 상자 공간 거리다. 안쪽이 음수이고 부호화 폭으로 잘린다. 위치는 상자 안이어야 한다.
float SampleMeshDistanceField(DistanceFieldMip mip, float3 volumePosition) {
    // 상자의 끝에서 반올림이 마지막 칸을 넘지 않게 한다.
    const float3 cellPosition = volumePosition * mip.volumeToCellScale + mip.volumeToCellAdd;
    const uint3 cell = uint3(clamp(cellPosition, 0.0, float3(mip.cells) - 1.0));
    const uint index = (cell.z * mip.cells.y + cell.y) * mip.cells.x + cell.x;
    const uint brick = distanceFieldIndirection.Load(mip.indirectionStart + index);
    float value = mip.maxEncodedDistance;
    if (brick != DistanceFieldEmptyBrick) {
        uint3 atlasSize;
        distanceFieldAtlas.GetDimensions(atlasSize.x, atlasSize.y, atlasSize.z);
        const uint slice = DistanceFieldAtlasBricksPerAxis * DistanceFieldAtlasBricksPerAxis;
        const uint3 brickCoord = uint3(brick % DistanceFieldAtlasBricksPerAxis,
                                       brick / DistanceFieldAtlasBricksPerAxis % DistanceFieldAtlasBricksPerAxis,
                                       brick / slice);
        const float3 local = saturate(cellPosition - float3(cell)) * float(DistanceFieldUniqueBrickSize);
        const float3 texel = float3(brickCoord * DistanceFieldBrickSize) + local + 0.5;
        const float encoded =
            distanceFieldAtlas.SampleLevel(distanceFieldAtlasSampler, texel / float3(atlasSize), 0.0);
        value = (encoded * 2.0 - 1.0) * mip.maxEncodedDistance;
    }

    return value;
}

// 올라온 mip 가운데 알맞은 것의 상자 공간 거리다: 가장 거친 mip부터 읽고, 표면에 가까우면 더 고운 mip을
// 읽는다. 에셋에 올라온 mip이 1 이상이어야 한다.
float DistanceToMeshSurface(uint asset, float3 volumePosition) {
    DistanceFieldMip mip = LoadDistanceFieldMip(asset, 0u);
    const uint residentMips = mip.residentMips;
    float value = SampleMeshDistanceField(mip, volumePosition);
    [loop]
    for (uint index = 1u; index < residentMips; ++index) {
        if (abs(value) > DistanceFieldFinerMipBand * mip.maxEncodedDistance) {
            break;
        }

        mip = LoadDistanceFieldMip(asset, index);
        value = SampleMeshDistanceField(mip, volumePosition);
    }

    return value;
}

// 반 voxel 차분의 기울기다(상자 공간, 정규화하지 않는다). 표면 가까이에서만 뜻이 있다.
float3 MeshDistanceFieldGradient(DistanceFieldMip mip, float3 volumePosition) {
    const float3 offset = 0.5 / (float(DistanceFieldUniqueBrickSize) * mip.volumeToCellScale);
    const float3 x = float3(offset.x, 0.0, 0.0);
    const float3 y = float3(0.0, offset.y, 0.0);
    const float3 z = float3(0.0, 0.0, offset.z);
    return float3(SampleMeshDistanceField(mip, volumePosition + x) - SampleMeshDistanceField(mip, volumePosition - x),
                  SampleMeshDistanceField(mip, volumePosition + y) - SampleMeshDistanceField(mip, volumePosition - y),
                  SampleMeshDistanceField(mip, volumePosition + z) - SampleMeshDistanceField(mip, volumePosition - z));
}

// 상대 world 위치에서 객체 표면까지의 거리(cm)다. 상자까지가 maxDistance 이상이거나 올라온 mip이 없으면
// maxDistance다. 축 배율이 다르면 가장 작은 배율을 써서 실제보다 멀다고 하지 않는다.
float DistanceToObjectSurface(DistanceFieldObject object, float3 relativePosition, float maxDistance) {
    const float3 volumePosition = DistanceFieldTransformPosition(object.worldToVolume, relativePosition);
    const float3 clamped = clamp(volumePosition, -object.volumeExtent, object.volumeExtent);
    const float3 toBox = (abs(volumePosition) - object.volumeExtent) * object.volumeToWorldScale;
    const float outside = length(max(toBox, 0.0));
    const float inside = min(max(toBox.x, max(toBox.y, toBox.z)), 0.0);
    const float boxDistance = outside + inside;
    float value = maxDistance;
    if (boxDistance < maxDistance && LoadDistanceFieldMip(object.asset, 0u).residentMips != 0u) {
        value = DistanceToMeshSurface(object.asset, clamped) * object.volumeScale + max(boxDistance, 0.0);
        // 안쪽의 음수 거리가 상자 밖으로 나가지 않게 한다.
        value = max(value, boxDistance);
    }

    return value;
}
