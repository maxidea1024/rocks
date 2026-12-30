#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>

namespace rocks::editor::detail {

// Actor 임시 숨김 기록이다(Docs/Design/RocksStrata 44.4.2절 3): 값이 바뀐 Actor와 뒤 값을 갖는다.
// 앞 값은 모두 그 반대다(이미 그 값인 Actor는 넣지 않는다). 숨김은 문서 내용이 아니라
// revision을 올리지 않고 패키지를 dirty로 만들지 않으며, 객체를 붙잡지 않는다. 적용할 때 없는
// Actor는 건너뛴다.
class ActorVisibilityStep final : public StructuralStep {
public:
    // 만든 때는 아직 적용하지 않은 쪽(redo 쪽)이다. Apply(false)가 hidden을 쓴다.
    ActorVisibilityStep(Allocator& allocator, WorldDocument& document, bool hidden) noexcept;

    // actors를 둔다(중복 없음). 오류: 할당 실패 OutOfMemory.
    Result<void> Init(Span<const ObjectHandle> actors) noexcept;

    Result<void> CheckApply() const noexcept override;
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

    // 끝난 Actor는 뺀다(숨김은 내용이 아니라 Destroyed를 내지 않는다). 할당하지 않는다.
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;

    bool HasEffect() const noexcept override {
        return !actors_.IsEmpty();
    }

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override {
        return actors_.Size() * sizeof(ObjectHandle);
    }

private:
    WorldDocument& document_;
    Array<ObjectHandle> actors_;
    const bool hidden_;
    bool redoSide_ = true;
    // 마지막 Apply가 모든 Actor를 맞췄는가다.
    bool settled_ = true;
    // 마지막 Apply가 바꾼 Actor 수다.
    usize changed_ = 0;
};

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
