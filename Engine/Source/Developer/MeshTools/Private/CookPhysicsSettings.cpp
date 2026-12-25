#include "CookPhysicsSettings.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <MeshTools/CookedShapeFormatKey.h>
#include <Meta/GeneratedType.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsShapeCook.h>

// 물리 쿠킹 처리기 공용 설정 도우미다(Docs/Design/PhysicsModule 7.1.30절 PH6e3c, 9.9.3절 PH9e4).
namespace rocks::cook_physics {

Result<const PhysicsSettings*> FindCookPhysicsSettings(const config::ConfigContext* settings,
                                                       const LogCategory& category,
                                                       const char* what) noexcept {
    using FindResult = Result<const PhysicsSettings*>;
    if (settings == nullptr) {
        Log::Error(category,
                   "The host settings did not boot; {What} physics shapes cannot be cooked with "
                   "the project physics settings",
                   what);
        return FindResult::Failure(ErrorCode::InvalidArgument);
    }

    const void* physics = settings->FindSettings(GeneratedType<PhysicsSettings>::Id());
    if (physics == nullptr) {
        Log::Error(category,
                   "The physics settings are not registered in the host settings; {What} physics "
                   "shapes cannot be cooked with the project physics settings",
                   what);
        return FindResult::Failure(ErrorCode::NotFound);
    }

    return FindResult::Success(static_cast<const PhysicsSettings*>(physics));
}

} // namespace rocks::cook_physics

namespace rocks {

void WriteCookedShapeFormatKey(NuggetKeyWriter& writer, const PhysicsSettings& settings) noexcept {
    const CookedShapeFormat format =
        CurrentCookedShapeFormat(settings.collisionMarginFraction, settings.collisionMarginMax);
    writer.WriteU64(format.libraryVersion);
    writer.WriteU64(format.libraryCommit);
    writer.WriteU32(format.libraryPatch);
    writer.WriteU32(format.schema);
    writer.WriteU32(format.axisMapping);
    writer.WriteU32(format.unitConversion);
    writer.WriteF32(format.collisionMarginFraction);
    writer.WriteF32(format.collisionMarginMax);
}

} // namespace rocks
