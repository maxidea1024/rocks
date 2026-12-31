// 조립 메시의 붙임 표를 읽는다(Docs/Design/Polyte 11.4.1절과 11.5절, 배치는 Shared/PolyteLayout.h). 부품 공간의 값을 메시
// 공간으로 옮기는 변환이 있다. CPU 기준은 Renderer의 PolyteAttachmentReference.h다.
//
// 어디서나 attachment는 붙임 번호 + 1이고, 0이면 붙임에 속하지 않는다. 표는 RGBA32Float이고, 그 메시의 표가 시작하는
// 자리는 GPU Scene 항목 BoundsPad.z − 1이다. 장면에 조립 메시가 없으면 원소 하나짜리 버퍼이고 읽지 않는다.
//
// 사용 예:
//   const PolyteAttachment placed = LoadPolyteAttachment(polyteScene, polyteAttachments, row, item.attachment);
//   const PolyteSkinMatrix posed = PosePolyteAttachment(polyteSkin, polyteAttachments, placed, bones);
#pragma once

#include "/Engine/Private/Polyte/PolyteSkin.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"
#include "/Engine/Shared/PolyteLayout.h"

struct PolyteAttachment {
    // 거짓이면 나머지 값은 아무것도 옮기지 않는 값이다.
    bool placed;
    // 거울처럼 뒤집는 변환이다.
    bool mirrored;
    // 길이가 늘어나는 배수의 상한이다. 구의 반지름과 LOD 오차에 곱한다.
    float stretch;
    PolyteSkinMatrix transform;
    // 따라가는 본의 영향이 시작하는 원소와 그 수다. 스킨 메시가 아니면 0이다.
    uint influences;
    uint influenceCount;
};

// 붙임의 첫 원소다. attachment는 0이 아니어야 한다.
uint PolyteAttachmentElement(Buffer<float4> scene, uint row, uint attachment) {
    const uint table = (uint)scene[row * GpuSceneInstanceFloat4Count + GpuSceneBoundsPadFloat4].z - 1u;
    return table + (attachment - 1u) * PolyteAttachmentFloat4Count;
}

PolyteAttachment LoadPolyteAttachment(Buffer<float4> scene, Buffer<float4> attachments, uint row, uint attachment) {
    PolyteAttachment result;
    result.placed = attachment != 0u;
    result.mirrored = false;
    result.stretch = 1.0;
    result.transform.column0 = float4(1.0, 0.0, 0.0, 0.0);
    result.transform.column1 = float4(0.0, 1.0, 0.0, 0.0);
    result.transform.column2 = float4(0.0, 0.0, 1.0, 0.0);
    result.influences = 0u;
    result.influenceCount = 0u;
    if (result.placed) {
        const uint first = PolyteAttachmentElement(scene, row, attachment);
        const float4 info = attachments[first + PolyteAttachmentInfoFloat4];
        result.mirrored = info.x < 0.0;
        result.stretch = abs(info.x);
        result.transform.column0 = attachments[first];
        result.transform.column1 = attachments[first + 1u];
        result.transform.column2 = attachments[first + 2u];
        // 표의 처음부터 센 자리다.
        result.influences = first - (attachment - 1u) * PolyteAttachmentFloat4Count + (uint)info.y;
        result.influenceCount = (uint)info.z;
    }

    return result;
}

// 앞면이 도는 방향을 붙임이 뒤집는가다.
bool PolyteAttachmentIsMirrored(Buffer<float4> scene, Buffer<float4> attachments, uint row, uint attachment) {
    bool mirrored = false;
    if (attachment != 0u) {
        mirrored =
            attachments[PolyteAttachmentElement(scene, row, attachment) + PolyteAttachmentInfoFloat4].x < 0.0;
    }

    return mirrored;
}

// 구를 메시 공간으로 옮긴다. 본은 따라가지 않는다(8.6절). 노드와 cluster가 같은 구에 같은 값을 얻어야 하므로 precise다.
float4 PlacePolyteSphere(PolyteAttachment attachment, float4 sphere) {
    precise float4 result = sphere;
    if (attachment.placed) {
        result = float4(PolyteSkinPosition(attachment.transform, sphere.xyz), sphere.w * attachment.stretch);
    }

    return result;
}

// first로 옮긴 뒤 second로 옮기는 행렬의 열 하나다. column은 second의 열이다.
float4 PolyteChainedColumn(PolyteSkinMatrix first, float4 column) {
    precise float4 result = first.column0 * column.x + first.column1 * column.y + first.column2 * column.z;
    result.w += column.w;
    return result;
}

// 따라가는 본까지 넣은 변환이다. bones는 LoadPolyteRowBones의 값이고 0이면 붙임의 변환 그대로다.
PolyteSkinMatrix PosePolyteAttachment(Buffer<float4> skin, Buffer<float4> attachments, PolyteAttachment attachment,
                                      uint bones) {
    PolyteSkinMatrix result = attachment.transform;
    if (bones != 0u && attachment.influenceCount != 0u) {
        precise float4 column0 = 0.0.xxxx;
        precise float4 column1 = 0.0.xxxx;
        precise float4 column2 = 0.0.xxxx;
        [loop]
        for (uint index = 0u; index < attachment.influenceCount; ++index) {
            const float4 pair = attachments[attachment.influences + index / PolyteAttachmentInfluencesPerFloat4];
            const float2 influence = index % PolyteAttachmentInfluencesPerFloat4 == 0u ? pair.xy : pair.zw;
            const PolyteSkinMatrix bone = LoadPolyteBone(skin, bones, (uint)influence.x);
            column0 += bone.column0 * influence.y;
            column1 += bone.column1 * influence.y;
            column2 += bone.column2 * influence.y;
        }

        result.column0 = PolyteChainedColumn(attachment.transform, column0);
        result.column1 = PolyteChainedColumn(attachment.transform, column1);
        result.column2 = PolyteChainedColumn(attachment.transform, column2);
    }

    return result;
}

// 옮긴 뒤의 축(부품 공간의 x, y, z가 놓이는 방향)이다.
float3x3 PolyteMatrixAxes(PolyteSkinMatrix transform) {
    return float3x3(transform.column0.x, transform.column1.x, transform.column2.x, transform.column0.y,
                    transform.column1.y, transform.column2.y, transform.column0.z, transform.column1.z,
                    transform.column2.z);
}

// 길이가 늘어나는 배수의 상한이다(C++ PolyteAttachmentStretch와 같은 식).
float PolyteMatrixStretch(PolyteSkinMatrix transform) {
    const float3x3 axes = PolyteMatrixAxes(transform);
    const float xy = abs(dot(axes[0], axes[1]));
    const float yz = abs(dot(axes[1], axes[2]));
    const float zx = abs(dot(axes[2], axes[0]));
    return sqrt(max(dot(axes[0], axes[0]) + xy + zx,
                    max(dot(axes[1], axes[1]) + xy + yz, dot(axes[2], axes[2]) + yz + zx)));
}

// 법선을 옮긴다. 축마다 다른 배율이어도 표면에 수직이고, 거울처럼 뒤집어도 바깥을 본다.
float3 PolytePlacedNormal(PolyteSkinMatrix transform, float3 normal) {
    float3x3 axes = PolyteMatrixAxes(transform);
    // 아주 작거나 큰 배율에서 넓이의 제곱이 float 범위를 벗어나지 않게 한다.
    const float3 longest = max(abs(axes[0]), max(abs(axes[1]), abs(axes[2])));
    axes /= max(longest.x, max(longest.y, longest.z));
    const float3 across = cross(axes[1], axes[2]);
    const float side = dot(axes[0], across) < 0.0 ? -1.0 : 1.0;
    return normalize((across * normal.x + cross(axes[2], axes[0]) * normal.y + cross(axes[0], axes[1]) * normal.z) *
                     side);
}

// 상자를 붙임이 놓인 자리로 옮긴다. transform은 PosePolyteAttachment의 값이다.
PolyteSkinnedBox PlacePolyteBox(PolyteSkinMatrix transform, float3 center, float3 extent) {
    PolyteSkinnedBox box;
    box.center = PolyteSkinPosition(transform, center);
    box.extent = PolyteSkinExtent(transform, extent);
    box.stretch = PolyteMatrixStretch(transform);
    box.spread = 0.0;
    return box;
}
