#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonBonePose.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/StructuralStep.h>

namespace rocks::editor {

// 본 자세 바꾸기 기록이다(Docs/Design/MeshEditor 17.13절 1): 앞뒤 목록을 통째로 쥔다. 자세는 문서
// 내용이 아니라 revision을 올리지 않고 패키지를 dirty로 만들지 않으며, 객체를 붙잡지 않는다. 창이
// 먼저 닫혔으면 아무 일도 하지 않는다.
class SkeletonBonePoseStep final : public StructuralStep {
public:
    // 만든 때는 아직 적용하지 않은 쪽(redo 쪽)이다. Apply(false)가 after를 쓴다.
    SkeletonBonePoseStep(WeakPtr<SkeletonBonePose>&& pose, const BoneOffsetList& before,
                         const BoneOffsetList& after) noexcept
        : pose_(Move(pose)), before_(before), after_(after) {
    }

    Result<void> CheckApply() const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;

    bool ChangesContent() const noexcept override {
        return false;
    }

    bool TouchesObjects() const noexcept override {
        return false;
    }

    bool HasEffect() const noexcept override {
        return !pose_.IsExpired();
    }

    // 객체를 쥐지 않아 바꿀 것이 없다.
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;

    // 두 목록의 본 수다(적어도 1).
    usize BoxCount() const noexcept override;

private:
    WeakPtr<SkeletonBonePose> pose_;
    BoneOffsetList before_;
    BoneOffsetList after_;
    bool redoSide_ = true;
    // 마지막 Apply가 바꾼 수다.
    usize changed_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
