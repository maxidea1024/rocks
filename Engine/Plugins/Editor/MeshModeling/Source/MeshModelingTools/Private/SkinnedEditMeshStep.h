#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <DynamicMesh/MeshChange.h>
#include <EditorBackend/Transactions/StructuralStep.h>

namespace rocks::editor {

class SkinnedEditMesh;

namespace detail {

// 편집 중인 메시의 상태 하나에서 다음으로 가는 단계다(Docs/Design/MeshModeling 3.2절). 메시, 기준,
// 남은 변경의 수를 함께 바꾼다. 에셋의 내용이 아니라 편집 사본이라 저장할 것으로 세지 않는다.
// 주인은 const SkinnedEditMesh*다.
class SkinnedEditMeshStep final : public StructuralStep {
public:
    SkinnedEditMeshStep(SkinnedEditMesh& target, Allocator& allocator, uint32 countBefore,
                        uint32 countAfter) noexcept;

    // 기록할 상태를 담는다. 단계를 기록부에 넣기 전에 한 번 부른다.
    Result<void> Capture(const DynamicMesh& meshBefore, const DynamicMesh& meshAfter,
                         const DynamicMesh& baseBefore, const DynamicMesh& baseAfter) noexcept;
    // 기준의 원본이 바뀌는 단계다. Capture처럼 한 번 부른다. 부르지 않으면 그대로다.
    void CaptureSource(const ContentHash& before, const ContentHash& after) noexcept;
    // 메시도 기준도 그대로인지다.
    bool KeepsMeshes() const noexcept;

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
        return target_ != nullptr;
    }
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    usize BoxCount() const noexcept override {
        return 1;
    }
    usize SnapshotBytes() const noexcept override;

private:
    // 뗐으면 null이다.
    SkinnedEditMesh* target_;
    Allocator& allocator_;
    MeshChange mesh_;
    MeshChange base_;
    uint32 countBefore_;
    uint32 countAfter_;
    ContentHash sourceBefore_{};
    ContentHash sourceAfter_{};
    bool changesSource_ = false;
    bool redoSide_ = false;
    bool applied_ = false;
};

} // namespace detail

} // namespace rocks::editor
