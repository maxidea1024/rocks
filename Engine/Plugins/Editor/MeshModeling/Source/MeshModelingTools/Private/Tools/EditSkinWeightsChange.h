#pragma once

#include <Core/Containers/Array.h>
#include <MeshModelingTools/MeshToolChange.h>
#include <MeshOperations/EditedBoneWeights.h>

namespace rocks::editor {

class EditSkinWeightsTool;

// 한 획이 바꾼 가중치다(Docs/Design/MeshModeling 6.7절 — UE FMeshSkinWeightsChange). 0으로 기억한
// 본도 함께 돌아간다.
class EditSkinWeightsChange final : public MeshToolChange {
public:
    EditSkinWeightsChange(EditSkinWeightsTool& tool, Array<uint32>&& vertices,
                          Array<EditedBoneWeights>&& before,
                          Array<EditedBoneWeights>&& after) noexcept;

    Result<void> Apply() noexcept override;
    Result<void> Revert() noexcept override;
    usize ByteSize() const noexcept override;

private:
    EditSkinWeightsTool& tool_;
    Array<uint32> vertices_;
    Array<EditedBoneWeights> before_;
    Array<EditedBoneWeights> after_;
};

} // namespace rocks::editor
