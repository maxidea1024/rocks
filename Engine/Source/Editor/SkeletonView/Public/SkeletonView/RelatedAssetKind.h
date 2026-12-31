#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 관련 에셋 줄의 칸이다(Docs/Design/MeshEditor 20.3절). 값의 차례가 줄의 차례다.
enum class RelatedAssetKind : uint8 {
    Skeleton,
    SkeletalMesh,
    // AnimationAsset과 파생이다(클립, 블렌드, 컴포지션).
    Animation,
    AnimationGraph,
    PhysicsAsset,
};

} // namespace rocks::editor
