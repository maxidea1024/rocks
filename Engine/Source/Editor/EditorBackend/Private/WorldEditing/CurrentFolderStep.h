#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>

namespace rocks::editor::detail {

// 현재 폴더 바꾸기 기록이다(Docs/Design/RocksStrata 46.6절): 앞뒤 폴더 id를 갖는다. 현재 폴더는
// 문서 내용이 아니라 revision을 올리지 않고 패키지를 dirty로 만들지 않으며, 객체를 붙잡지 않는다.
class CurrentFolderStep final : public StructuralStep {
public:
    // 만든 때는 아직 적용하지 않은 쪽(redo 쪽)이다. Apply(false)가 after를 쓴다.
    CurrentFolderStep(WorldDocument& document, const Guid& before, const Guid& after) noexcept
        : document_(document), before_(before), after_(after) {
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

    // 객체를 쥐지 않아 바꿀 것이 없다.
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override {
        return 0;
    }

private:
    WorldDocument& document_;
    const Guid before_;
    const Guid after_;
    bool redoSide_ = true;
    // 마지막 Apply가 바꾼 수다.
    usize changed_ = 0;
};

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
