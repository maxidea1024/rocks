// cluster의 정점이나 brick을 인스턴스 local로 옮기는 자세다(Docs/Design/Polyte 8.7절과 11.5.3절): 조립 메시의 부품이면
// 붙임의 변환 하나이고, 스킨 메시면 정점마다 본을 섞는다. 둘 다 아니면 옮기지 않는다. 위치를 읽는 셰이더는 모두 이것을 거쳐야
// 이웃한 cluster의 같은 정점이 bit까지 같은 자리에 놓인다.
//
// 사용 예:
//   const PolytePose pose =
//       LoadPolytePose(polyteScene, polyteSkin, polyteAttachments, draw.row, draw.attachment, cluster, false);
//   const float3 local = LoadPolytePosedPosition(polytePages, polyteSkin, cluster, vertexIndex, pose);
#pragma once

#include "/Engine/Private/Polyte/PolyteAttachment.rsh"
#include "/Engine/Private/Polyte/PolytePage.rsh"
#include "/Engine/Private/Polyte/PolyteSkin.rsh"

struct PolytePose {
    // 참이면 모든 정점이 placement를 따른다.
    bool placed;
    // placement가 거울처럼 뒤집는다.
    bool mirrored;
    PolyteSkinMatrix placement;
    // placed가 거짓일 때 인스턴스의 본이 시작하는 자리다. 0이면 옮기지 않는다.
    uint bones;
};

// attachment는 그리는 목록의 값(PolyteDrawCluster)이고, previous면 이전 프레임의 자세다.
PolytePose LoadPolytePose(Buffer<float4> scene, Buffer<float4> skin, Buffer<float4> attachments, uint row,
                          uint attachment, PolyteCluster cluster, bool previous) {
    PolytePose pose = (PolytePose)0;
    if (attachment != 0u) {
        const PolyteAttachment placed = LoadPolyteAttachment(scene, attachments, row, attachment);
        uint bones = 0u;
        if (placed.influenceCount != 0u) {
            bones = LoadPolyteRowBones(scene, skin, row, previous);
        }

        pose.placed = true;
        pose.mirrored = placed.mirrored;
        pose.placement = PosePolyteAttachment(skin, attachments, placed, bones);
    } else if (cluster.influences != 0u) {
        pose.bones = LoadPolyteRowBones(scene, skin, row, previous);
    }

    return pose;
}

// 거짓이면 page의 값이 곧 인스턴스 local의 값이다.
bool PolytePoseMoves(PolytePose pose) {
    return pose.placed || pose.bones != 0u;
}

// 정점(voxel cluster면 brick) index의 변환이다. PolytePoseMoves가 참일 때만 뜻이 있다.
PolyteSkinMatrix LoadPolytePoseMatrix(ByteAddressBuffer pages, Buffer<float4> skin, PolyteCluster cluster, uint index,
                                      PolytePose pose) {
    PolyteSkinMatrix result = pose.placement;
    if (!pose.placed) {
        result = LoadPolyteSkinMatrix(pages, skin, cluster, index, pose.bones);
    }

    return result;
}

// 정점의 local 위치(cm)다.
float3 LoadPolytePosedPosition(ByteAddressBuffer pages, Buffer<float4> skin, PolyteCluster cluster, uint vertexIndex,
                               PolytePose pose) {
    precise float3 position = LoadPolytePosition(pages, cluster, vertexIndex);
    if (PolytePoseMoves(pose)) {
        position = PolyteSkinPosition(LoadPolytePoseMatrix(pages, skin, cluster, vertexIndex, pose), position);
    }

    return position;
}

// 법선을 옮긴다. transform은 LoadPolytePoseMatrix의 값이다. 본의 변환은 늘이거나 뒤집지 않는다고 보고 그대로 돌린다.
float3 PolytePoseNormal(PolytePose pose, PolyteSkinMatrix transform, float3 normal) {
    float3 result;
    if (pose.placed) {
        result = PolytePlacedNormal(transform, normal);
    } else {
        result = PolyteSkinDirection(transform, normal);
    }

    return result;
}
