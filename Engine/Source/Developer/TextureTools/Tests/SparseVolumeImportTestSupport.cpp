#include "SparseVolumeImportTestSupport.h"

#include <AssetCooker/AssetCooker.module.generated.h>

namespace rocks::sparse_volume_import_test {

bool RegisterSceneTypes(ModuleRegistration& registration) noexcept {
    return static_cast<bool>(generated::AssetCooker::RegisterModuleTypes(registration));
}

} // namespace rocks::sparse_volume_import_test
