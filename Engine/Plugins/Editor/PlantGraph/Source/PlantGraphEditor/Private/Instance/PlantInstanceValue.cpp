#include "PlantInstanceValue.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

PlantInstanceValue ReadPlantInstanceValue(const PlantGraphParameter& parameter,
                                          Span<const PlantParameterOverride> overrides) noexcept {
    PlantInstanceValue out{.number = parameter.number, .object = parameter.object.asset};
    for (const PlantParameterOverride& value : overrides) {
        if (value.id != parameter.id) {
            continue;
        }

        out.isSet = true;
        if (value.type == parameter.type) {
            out.number = value.number;
            out.object = value.object.asset;
        } else {
            out.issue = PlantInstanceIssue::TypeChanged;
        }

        break;
    }

    if (HasPlantRange(parameter.type) && parameter.minimum <= parameter.maximum &&
        (out.number < parameter.minimum || out.number > parameter.maximum)) {
        out.number = math::Clamp(out.number, parameter.minimum, parameter.maximum);
        if (out.issue == PlantInstanceIssue::None) {
            out.issue = PlantInstanceIssue::OutOfRange;
        }
    }

    return out;
}

} // namespace rocks::plant
