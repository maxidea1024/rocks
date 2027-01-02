#include "PlantExportNode.h"

namespace rocks::plant {

Result<PlantValue> RunExport([[maybe_unused]] const PlantExportSettings& settings,
                             PlantNodeCall& call) noexcept {
    return Result<PlantValue>::Success(*call.Find(0));
}

} // namespace rocks::plant
