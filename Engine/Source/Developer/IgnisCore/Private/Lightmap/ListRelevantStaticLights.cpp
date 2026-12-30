#include <IgnisCore/Lightmap/ListRelevantStaticLights.h>

#include <IgnisCore/Estimate/DeterministicBody.h>

#include "../Scene/BakeLightsNear.h"

namespace rocks::ignis {

Result<void> ListRelevantStaticLights(const BakeScene& scene, uint32 allocation,
                                      Array<uint32>& out) noexcept {
    out.Clear();
    bool isListed = true;
    RunDeterministicBody([&]() noexcept {
        ForEachBakeLightNear(scene, allocation, [&](uint32 light) noexcept {
            if (scene.lights[light].mobility == BakeLightMobility::Static) {
                isListed = isListed && static_cast<bool>(out.TryPushBack(light));
            }
        });
    });
    return isListed ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
}

} // namespace rocks::ignis
