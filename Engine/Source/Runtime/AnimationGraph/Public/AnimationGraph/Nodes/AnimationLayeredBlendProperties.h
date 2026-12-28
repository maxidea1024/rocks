#pragma once

#include <AnimationGraph/Nodes/AnimationLayerCurveBlend.h>
#include <AnimationGraph/Nodes/AnimationLayerMode.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본별 섞기 노드의 속성이다(Docs/Design/AnimationGraph 14.8절, UE FAnimNode_LayeredBoneBlend).
ROCKS_STRUCT()
struct AnimationLayeredBlendProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationLayeredBlendProperties(Allocator& allocator) noexcept : layers(allocator) {
    }

    // 층마다 pose와 가중의 핀이 생긴다. 한 본을 두 층이 덮으면 뒤의 것이 이긴다.
    ROCKS_PROPERTY(Edit, Category = "Layers", FixedSize, MaxElements = 64)
    Array<AnimationPoseLayer> layers;
    ROCKS_PROPERTY(Edit, Category = "Layers", DisplayName = "Blend Mode")
    AnimationLayerMode mode = AnimationLayerMode::Branch;
    // 회전과 크기를 부모가 아니라 메시를 기준으로 섞는다.
    ROCKS_PROPERTY(Edit, Category = "Layers", DisplayName = "Mesh Space Rotation Blend")
    bool meshSpaceRotation = false;
    ROCKS_PROPERTY(Edit, Category = "Layers", DisplayName = "Root Space Rotation Blend",
                   EnableIf = "meshSpaceRotation")
    bool rootSpaceRotation = false;
    ROCKS_PROPERTY(Edit, Category = "Layers", DisplayName = "Mesh Space Scale Blend")
    bool meshSpaceScale = false;
    ROCKS_PROPERTY(Edit, Category = "Layers", DisplayName = "Curve Blend Option")
    AnimationLayerCurveBlend curveBlend = AnimationLayerCurveBlend::Override;
    // LOD 번호가 이보다 크면 바탕을 그대로 넘긴다. -1이면 늘 한다.
    ROCKS_PROPERTY(Edit, Category = "Performance", DisplayName = "Max LOD", Min = -1)
    int32 maxLod = -1;
};

} // namespace rocks
