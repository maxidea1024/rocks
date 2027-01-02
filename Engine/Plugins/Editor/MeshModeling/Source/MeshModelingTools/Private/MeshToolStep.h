#pragma once

#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <MeshModelingTools/MeshToolChange.h>

namespace rocks::editor {

class MeshToolSession;

namespace detail {

// 도구가 켜진 동안의 기록 하나다(Docs/Design/MeshModeling 2.4절 — UE FToolCommandChangeWrapper).
// 에셋의 내용을 바꾸지 않아 저장할 것이 생겼다고 표시되지 않는다. 주인은
// 세션(const MeshToolSession*)이고, 도구가 끝나면 세션이 기록부에서 뗀다.
class MeshToolStep final : public StructuralStep {
public:
    // change가 비면 도구를 켠 기록이다. 이것을 되돌리면 도구가 취소된다.
    MeshToolStep(MeshToolSession& session, UniquePtr<MeshToolChange>&& change) noexcept;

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
    bool DetachFrom(const void* owner) noexcept override;
    bool HasEffect() const noexcept override {
        return session_ != nullptr;
    }
    // 객체를 쥐지 않아 바꿀 것이 없다.
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    usize BoxCount() const noexcept override {
        return 1;
    }
    usize SnapshotBytes() const noexcept override;

    // 기록하지 못했을 때 변경을 돌려준다.
    UniquePtr<MeshToolChange> TakeChange() noexcept;

private:
    // 뗐으면 null이다.
    MeshToolSession* session_;
    UniquePtr<MeshToolChange> change_;
    const bool isStart_;
    bool redoSide_ = false;
    bool changed_ = false;
};

} // namespace detail

} // namespace rocks::editor
