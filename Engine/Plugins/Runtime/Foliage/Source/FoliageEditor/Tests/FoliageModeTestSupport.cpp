// 식생 모드 시험의 타입 등록이다.
#include "FoliageModeTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <FoliageEditor/FoliageEditor.module.generated.h>
#include <FoliageEditor/FoliageEditorUserSettings.generated.h>

namespace rocks::test::foliage_mode_support {

bool RegisterFoliageModeTypes(ModuleRegistration& modules) noexcept {
    return RegisterWorldIntegrationTypes(modules).IsOk() &&
           RegisterProceduralMeshTypes(modules).IsOk() && RegisterTerrainTypes(modules).IsOk() &&
           RegisterFoliageTypes(modules).IsOk() &&
           generated::FoliageEditor::RegisterModuleTypes(modules).IsOk();
}

bool RegisterFoliageModeSettings(FoliageConfig& settings) noexcept {
    config::ConfigContext& context = settings.fixture.Context();
    return generated::FoliageEditor::RegisterModuleTypes(settings.fixture.registration).IsOk() &&
           context.RegisterSettings<FoliageEditorUserSettings>().IsOk() && context.Sync().IsOk();
}

} // namespace rocks::test::foliage_mode_support
#endif
