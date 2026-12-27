#include <Material/MaterialDraftDefault.h>
#include <MaterialSchema/MaterialParameterInfo.h>

namespace rocks {

const MaterialDraftDefault*
FindMaterialDraftDefault(Span<const MaterialDraftDefault> drafts,
                         const material::MaterialParameterInfo& parameter) noexcept {
    switch (parameter.type) {
    case material::MaterialParameterType::Scalar:
    case material::MaterialParameterType::Vector:
    case material::MaterialParameterType::DoubleVector:
    case material::MaterialParameterType::DynamicBool:
        break;
    default:
        return nullptr;
    }

    for (const MaterialDraftDefault& draft : drafts) {
        if (draft.parameterId == parameter.key.parameterId &&
            draft.owner == parameter.defaultOwner && draft.type == parameter.type) {
            return &draft;
        }
    }

    return nullptr;
}

} // namespace rocks
