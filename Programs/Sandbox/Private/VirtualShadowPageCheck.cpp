#include "VirtualShadowPageCheck.h"

#include <Platform/Memory.h>

namespace sandbox {

using namespace rocks;

double VirtualShadowTestPage::DepthOf(uint32 word) const noexcept {
    if (word == 0) {
        return Empty;
    }

    const double depth = static_cast<double>(platform::BitCast<float>(word));
    const render::VirtualShadowProjection& projection = map.projection;
    return map.clipmap ? (0.5 - depth) * 2.0 * projection.depthRange : projection.nearZ / depth;
}

} // namespace sandbox
