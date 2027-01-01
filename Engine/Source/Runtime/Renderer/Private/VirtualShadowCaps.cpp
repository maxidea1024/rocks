#include <Renderer/VirtualShadowCaps.h>

#include <Base/Types.h>
#include <Graphics/Device.h>
#include <Renderer/PolyteGpu.h>

namespace rocks::render {

VirtualShadowCaps VirtualShadowCapsOf(const graphics::Device& device) noexcept {
    // 가장 큰 창의 한 변(texel)이다. 대상 없는 pass가 이만큼 되어야 한다.
    constexpr uint32 LargestWindow = 4096;
    VirtualShadowCaps caps;
    caps.supported =
        PolyteCapsOf(device).supported && device.Caps().limits.emptyPassExtent >= LargestWindow;
    return caps;
}

} // namespace rocks::render
