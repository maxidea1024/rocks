#include "EditSkinWeightsChange.h"
#include "EditSkinWeightsTool.h"

#include <Core/Move.h>

namespace rocks::editor {

EditSkinWeightsChange::EditSkinWeightsChange(EditSkinWeightsTool& tool, Array<uint32>&& vertices,
                                             Array<EditedBoneWeights>&& before,
                                             Array<EditedBoneWeights>&& after) noexcept
    : tool_(tool), vertices_(Move(vertices)), before_(Move(before)), after_(Move(after)) {
}

Result<void> EditSkinWeightsChange::Apply() noexcept {
    tool_.SetWeights(vertices_.View(), after_.View());
    return Result<void>::Success();
}

Result<void> EditSkinWeightsChange::Revert() noexcept {
    tool_.SetWeights(vertices_.View(), before_.View());
    return Result<void>::Success();
}

usize EditSkinWeightsChange::ByteSize() const noexcept {
    return sizeof(*this) + vertices_.Size() * (sizeof(uint32) + 2 * sizeof(EditedBoneWeights));
}

} // namespace rocks::editor
