#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Skeleton Tree 탭이 보일 뼈대가 있는지다(AnimationPreviewSkeleton::Status).
enum class AnimationSkeletonStatus : uint8 {
    // 화면에 보이는 캐릭터에 메시가 없다.
    NoMesh,
    // 메시나 스켈레톤 에셋을 읽지 못했다. 에셋 색인이 바뀌면 다시 읽어 본다.
    Unreadable,
    Ready
};

} // namespace rocks::editor
