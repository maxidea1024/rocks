#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PoseRetargetTools/ClipRetargetIssue.h>

namespace rocks {
class EditorPackageSet;
struct AssetDiagnostic;
} // namespace rocks

namespace rocks::clip_retarget {

// 컴포지션이 가리키는 에셋이다(Docs/Design/PoseRetarget 6.4절).
struct CompositionClips {
    explicit CompositionClips(Allocator& allocator) noexcept : ids(allocator) {
    }

    ObjectHandle skeleton;
    // AnimationComposition::clips의 차례다. 같은 클립은 한 번만 있다.
    Array<AssetId> ids;
    // 비어 있는 칸이 있다. 없어진 클립을 가리키던 칸도 비어 있다. 파생 컴포지션이면 쓸 수 없는
    // 바꾸기가 있을 때도 참이다.
    bool isMissing = false;
    // 부모가 있는 파생 컴포지션이다.
    bool isChild = false;
};

// 열린 composition을 읽는다. 파생 컴포지션이면 부모와 합친 것을 읽는다. out은 비어 있어야 한다.
// 오류: ReadMergedAnimationComposition의 것(쓸 수 없는 부모 InvalidArgument), OutOfMemory.
Result<void> ReadCompositionClips(EditorPackageSet& set, ObjectHandle composition,
                                  CompositionClips& out) noexcept;

// 열린 source를 복제할 수 없는 까닭이다. 자세한 까닭은 diagnostic에 적는다. 복제할 수 있으면
// None이고 diagnostic은 그대로다.
ClipRetargetIssue FindCopyIssue(const EditorPackageSet& set, AssetId source,
                                AssetDiagnostic& diagnostic) noexcept;

} // namespace rocks::clip_retarget
