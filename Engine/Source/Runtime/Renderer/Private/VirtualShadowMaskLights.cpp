#include "VirtualShadowMaskLights.h"

#include <RenderData/RenderLightDesc.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/VirtualShadowMaskBits.h>

namespace rocks::render {

Result<bool> SelectVirtualShadowMaskLights(const ViewLights& lights, const RenderLightTable& table,
                                           const ViewLightGrid& grid,
                                           Array<VirtualShadowMaskLight>& directional) noexcept {
    directional.Clear();
    bool hasLocal = false;
    const uint32 total = grid.directionalCount + grid.localCount;
    for (uint32 index = 0; index < total; ++index) {
        const shader::ShaderFloat4* const cells =
            &grid.forwardLightData[usize{index} * ForwardLightFloat4Count];
        if (!virtual_shadow_mask::TakesSlot(cells[ForwardLightShadowRow].y,
                                            cells[ForwardLightContactRow].w)) {
            continue;
        }

        if (index >= grid.directionalCount) {
            hasLocal = true;
            break;
        }

        const RenderLightDesc& light = table.Desc(lights.directional[index]);
        if (auto pushed = directional.TryPushBack({index, light.shadowSourceAngleFactor});
            !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    return Result<bool>::Success(hasLocal);
}

} // namespace rocks::render
