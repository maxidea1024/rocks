#include "RetargetFieldPath.h"

#include <PoseRetarget/RetargetStepDrivers.h>

namespace rocks {

bool RetargetStepDrivers::HasRow(Name chain) const noexcept {
    for (const RetargetDrivenField& driven : fields) {
        if (driven.chain == chain && chain != Name{}) {
            return true;
        }
    }

    return false;
}

bool RetargetStepDrivers::HasField(Name chain, StringView field) const noexcept {
    for (const RetargetDrivenField& driven : fields) {
        if (driven.chain == chain && retarget_detail::IsInField(driven.field.View(), field)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
