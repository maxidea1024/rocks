#pragma once

#include <MeshModelingTools/MeshToolChange.h>
#include <MeshOperations/MeshElementSelection.h>

namespace rocks::editor {

class EditSkinWeightsTool;

// 고른 것이 바뀐 것이다(Docs/Design/MeshModeling 7.10절).
class SkinWeightSelectionChange final : public MeshToolChange {
public:
    SkinWeightSelectionChange(EditSkinWeightsTool& tool, MeshElementSelection&& before,
                              MeshElementSelection&& after) noexcept;

    Result<void> Apply() noexcept override;
    Result<void> Revert() noexcept override;
    usize ByteSize() const noexcept override;

private:
    EditSkinWeightsTool& tool_;
    MeshElementSelection before_;
    MeshElementSelection after_;
};

} // namespace rocks::editor
