#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class EditorPackageSet;
}

namespace rocks::clip_retarget {

// 컴포지션이 가리키는 에셋이다(Docs/Design/PoseRetarget 6.4절).
struct CompositionClips {
    explicit CompositionClips(Allocator& allocator) noexcept : ids(allocator) {
    }

    ObjectHandle skeleton;
    // AnimationComposition::clips의 차례다. 같은 클립은 한 번만 있다.
    Array<AssetId> ids;
    // 비어 있는 칸이 있다. 없어진 클립을 가리키던 칸도 비어 있다.
    bool isMissing = false;
};

// 열린 composition을 읽는다. out은 비어 있어야 한다. 오류: 빌리는 오류, OutOfMemory.
Result<void> ReadCompositionClips(EditorPackageSet& set, ObjectHandle composition,
                                  CompositionClips& out) noexcept;

} // namespace rocks::clip_retarget
