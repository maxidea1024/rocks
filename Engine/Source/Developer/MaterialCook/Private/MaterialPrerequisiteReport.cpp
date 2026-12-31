#include "MaterialPrerequisiteReport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCookLog.h"

#include <AssetCooker/CookProcessor.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialSchema/MaterialPrerequisite.h>

// 쿠킹의 속성 선행 진단이다(Docs/Design/MaterialSystem 12.8절 개정 208, 결정 MD12).
namespace rocks::detail {

Result<bool> ReportMaterialPrerequisites(CookContext& context,
                                         Span<const MaterialPrerequisiteUse> uses,
                                         bool cooking) noexcept {
    const AssetId asset = context.entry != nullptr ? context.entry->id : AssetId{};
    constexpr uint64 Code =
        static_cast<uint64>(material::MaterialDiagnosticCode::PrerequisiteMissing);
    bool blocked = false;
    for (const MaterialPrerequisiteUse& use : uses) {
        const StringView prerequisite = material::MaterialPrerequisiteId(use.prerequisite);
        if (cooking && !use.parameterOverride) {
            blocked = true;
            Log::Error(LogMaterialCook,
                       "Material {Asset} sets {Field}, which has no effect until prerequisite "
                       "{Prerequisite} exists; clear the value to cook it",
                       asset, use.field, prerequisite);
            continue;
        }

        Log::Warning(LogMaterialCook,
                     "Material {Asset} sets {Field}, which has no effect until prerequisite "
                     "{Prerequisite} exists",
                     asset, use.field, prerequisite);
        if (context.warnings == nullptr) {
            continue;
        }

        if (auto pushed = context.warnings->TryPushBack(
                CookDiagnostic{AssetDiagnosticCode::MaterialTranslationWarning, true, asset, asset,
                               Code, ErrorCode::None});
            !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    return Result<bool>::Success(blocked);
}

} // namespace rocks::detail

#endif // ROCKS_WITH_EDITOR_DATA
