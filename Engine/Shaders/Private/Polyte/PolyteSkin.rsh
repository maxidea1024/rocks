// Polyte 정점과 상자를 뼈로 옮긴다(Docs/Design/Polyte 8.5–8.7절, UE NaniteVertexDeformation.ush와
// NaniteClusterCulling.usf SkinClusterBounds). C++의 Renderer/PolyteSkinReference.h와 같은 값을 낸다.
//
// skin 자료(RGBA32Float)는 앞에 스킨 행마다의 머리를 모아 두고 그 뒤에 본을 둔다(Renderer SkinRecords.h). 머리의 번호는
// GPU Scene 항목 BoundsExtent.w − 1이다.
//
// 이웃한 cluster는 같은 정점을 따로 갖는다. 모든 pass가 이 함수를 불러야 bit까지 같은 자리가 나와 틈이 없다.
//
// 사용 예:
//   const PolyteSkinPose pose = LoadPolyteSkinPose(polyteScene, polyteSkin, draw.row, cluster);
//   const float3 local = LoadPolytePosedPosition(polytePages, polyteSkin, cluster, vertexIndex, pose.current);
#pragma once

#include "/Engine/Private/Polyte/PolytePage.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"

// 본 하나의 float4 수다(행 벡터 4×3 affine의 열 셋).
static const uint PolyteSkinBoneElements = 3u;

// 인스턴스의 본이 시작하는 자리다. 0이면 skin하지 않는다(정적 메시, 또는 pose가 없는 스킨 메시).
struct PolyteSkinPose {
    uint current;
    uint previous;
};

struct PolyteSkinMatrix {
    float4 column0;
    float4 column1;
    float4 column2;
};

// 뼈로 옮긴 상자다.
struct PolyteSkinnedBox {
    float3 center;
    float3 extent;
    // bind pose에서 길이 edge인 모서리는 옮긴 뒤 edge × stretch + spread를 거의 넘지 않는다.
    float stretch;
    float spread;
};

PolyteSkinPose LoadPolyteRowPose(Buffer<float4> scene, Buffer<float4> skin, uint row) {
    const uint slot = (uint)scene[row * GpuSceneInstanceFloat4Count + GpuSceneBoundsExtentFloat4].w;
    PolyteSkinPose pose = (PolyteSkinPose)0;
    if (slot != 0u) {
        const float4 header = skin[slot - 1u];
        // 본 수가 0이면 이번 프레임에 pose가 없다.
        if (header.z > 0.0) {
            pose.current = (uint)header.x;
            pose.previous = (uint)header.y;
        }
    }

    return pose;
}

PolyteSkinPose LoadPolyteSkinPose(Buffer<float4> scene, Buffer<float4> skin, uint row, PolyteCluster cluster) {
    PolyteSkinPose pose = (PolyteSkinPose)0;
    if (cluster.influences != 0u) {
        pose = LoadPolyteRowPose(scene, skin, row);
    }

    return pose;
}

PolyteSkinMatrix LoadPolyteBone(Buffer<float4> skin, uint bones, uint bone) {
    const uint element = bones + bone * PolyteSkinBoneElements;
    PolyteSkinMatrix result;
    result.column0 = skin[element];
    result.column1 = skin[element + 1u];
    result.column2 = skin[element + 2u];
    return result;
}

// 정점의 영향을 저장한 차례로 더한 행렬이다. 가중치는 큰 것부터 있으므로 0에서 멈춘다. 영향 수가 다른 이웃 cluster도
// 같은 차례로 같은 값을 더한다.
PolyteSkinMatrix LoadPolyteSkinMatrix(ByteAddressBuffer pages, Buffer<float4> skin, PolyteCluster cluster,
                                      uint vertexIndex, uint bones) {
    const uint stride = cluster.boneIndexBits + cluster.boneWeightBits;
    const uint last = PolyteBitMask(cluster.boneWeightBits);
    const float unit = 1.0 / float(max(last, 1u));
    const uint influences =
        cluster.page +
        (cluster.skinPlace + (cluster.boneCount + PolyteBonesPerWord - 1u) / PolyteBonesPerWord) * 4u;
    uint bit = vertexIndex * cluster.influences * stride;
    precise float4 column0 = 0.0.xxxx;
    precise float4 column1 = 0.0.xxxx;
    precise float4 column2 = 0.0.xxxx;
    [loop]
    for (uint index = 0u; index < cluster.influences; ++index) {
        const uint2 words = pages.Load2(influences + bit / 32u * 4u);
        const uint value = AlignPolyteBits(uint3(words, 0u), bit % 32u).x;
        const uint weightBits = (value >> cluster.boneIndexBits) & last;
        if (weightBits == 0u && last != 0u) {
            break;
        }

        // 영향이 하나뿐인 cluster는 가중치를 저장하지 않는다. 그때는 last와 weightBits가 모두 0이다.
        const float weight = weightBits == last ? 1.0 : float(weightBits) * unit;
        const PolyteSkinMatrix bone = LoadPolyteBone(skin, bones, value & PolyteBitMask(cluster.boneIndexBits));
        column0 += bone.column0 * weight;
        column1 += bone.column1 * weight;
        column2 += bone.column2 * weight;
        bit += stride;
    }

    PolyteSkinMatrix result;
    result.column0 = column0;
    result.column1 = column1;
    result.column2 = column2;
    return result;
}

float3 PolyteSkinPosition(PolyteSkinMatrix blend, float3 position) {
    precise const float4 homogeneous = float4(position, 1.0);
    precise const float3 result = float3(dot(homogeneous, blend.column0), dot(homogeneous, blend.column1),
                                         dot(homogeneous, blend.column2));
    return result;
}

float3 PolyteSkinDirection(PolyteSkinMatrix blend, float3 direction) {
    return normalize(float3(dot(direction, blend.column0.xyz), dot(direction, blend.column1.xyz),
                            dot(direction, blend.column2.xyz)));
}

// 정점의 local 위치(cm)다. bones는 PolyteSkinPose의 값이다.
float3 LoadPolytePosedPosition(ByteAddressBuffer pages, Buffer<float4> skin, PolyteCluster cluster, uint vertexIndex,
                               uint bones) {
    precise float3 position = LoadPolytePosition(pages, cluster, vertexIndex);
    if (bones != 0u) {
        position = PolyteSkinPosition(LoadPolyteSkinMatrix(pages, skin, cluster, vertexIndex, bones), position);
    }

    return position;
}

// 상자를 본마다 옮겨 합치는 동안의 값이다.
struct PolyteSkinnedBoxSum {
    float3 low;
    float3 high;
    // 가장 긴 축의 제곱과, 첫 본과 가장 멀리 갈라진 거리다.
    float stretchSquared;
    float spread;
    PolyteSkinMatrix first;
};

PolyteSkinnedBoxSum BeginPolyteSkinnedBox(PolyteSkinMatrix first) {
    PolyteSkinnedBoxSum sum;
    sum.low = 1.0e30.xxx;
    sum.high = -1.0e30.xxx;
    sum.stretchSquared = 0.0;
    sum.spread = 0.0;
    sum.first = first;
    return sum;
}

// 상자의 반 크기를 행렬의 절댓값으로 옮긴다.
float3 PolyteSkinExtent(PolyteSkinMatrix bone, float3 extent) {
    return float3(dot(extent, abs(bone.column0.xyz)), dot(extent, abs(bone.column1.xyz)),
                  dot(extent, abs(bone.column2.xyz)));
}

void AddPolyteSkinnedBox(inout PolyteSkinnedBoxSum sum, PolyteSkinMatrix bone, float3 center, float3 extent) {
    const float3 moved = PolyteSkinPosition(bone, center);
    const float3 half_size = PolyteSkinExtent(bone, extent);
    sum.low = min(sum.low, moved - half_size);
    sum.high = max(sum.high, moved + half_size);
    const float3 axes = bone.column0.xyz * bone.column0.xyz + bone.column1.xyz * bone.column1.xyz +
                        bone.column2.xyz * bone.column2.xyz;
    sum.stretchSquared = max(sum.stretchSquared, max(axes.x, max(axes.y, axes.z)));
    PolyteSkinMatrix apart;
    apart.column0 = bone.column0 - sum.first.column0;
    apart.column1 = bone.column1 - sum.first.column1;
    apart.column2 = bone.column2 - sum.first.column2;
    sum.spread = max(sum.spread, length(abs(PolyteSkinPosition(apart, center)) + PolyteSkinExtent(apart, extent)));
}

PolyteSkinnedBox EndPolyteSkinnedBox(PolyteSkinnedBoxSum sum) {
    PolyteSkinnedBox box;
    box.center = (sum.low + sum.high) * 0.5;
    box.extent = (sum.high - sum.low) * 0.5;
    box.stretch = sqrt(sum.stretchSquared);
    box.spread = sum.spread;
    return box;
}
