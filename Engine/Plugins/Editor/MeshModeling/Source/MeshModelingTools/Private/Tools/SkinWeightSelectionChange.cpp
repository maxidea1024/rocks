#include "EditSkinWeightsTool.h"
#include "SkinWeightSelectionChange.h"

#include <Core/Move.h>

namespace rocks::editor {

SkinWeightSelectionChange::SkinWeightSelectionChange(EditSkinWeightsTool& tool,
                                                     MeshElementSelection&& before,
                                                     MeshElementSelection&& after) noexcept
    : tool_(tool), before_(Move(before)), after_(Move(after)) {
}

Result<void> SkinWeightSelectionChange::Apply() noexcept {
    return tool_.SetSelection(after_);
}

Result<void> SkinWeightSelectionChange::Revert() noexcept {
    return tool_.SetSelection(before_);
}

usize SkinWeightSelectionChange::ByteSize() const noexcept {
    return sizeof(*this) + (before_.Ids().Size() + after_.Ids().Size()) * sizeof(uint32);
}

} // namespace rocks::editor
