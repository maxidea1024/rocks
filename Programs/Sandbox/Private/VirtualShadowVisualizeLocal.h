#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

#include "VirtualShadowLocalMaskScene.h"
#include "VirtualShadowMaskPages.h"
#include "VirtualShadowMaskReceiver.h"
#include "VirtualShadowVisualizeSource.h"

namespace sandbox {

// 지역 광원 장면의 시각화 자료다. 광원 번호는 VirtualShadowLocalMaskScene의 것이다. 앞의 방향광은
// 가상 그림자의 맵이 없다고 본다.
class VirtualShadowVisualizeLocal final : public VirtualShadowVisualizeSource {
public:
    // pages는 장면의 것과 같은 페이지에 그린 정도를 더한 것이다(CopyWithDraws). 둘 다 이 객체보다
    // 오래 살아야 한다.
    VirtualShadowVisualizeLocal(const VirtualShadowLocalMaskScene& scene,
                                const VirtualShadowMaskPages& pages) noexcept
        : scene_(scene), pages_(pages), receiver_(scene.World()) {
    }

    const VirtualShadowMaskWorld& World() const noexcept override {
        return scene_.World();
    }

    const VirtualShadowMaskPages& Pages() const noexcept override {
        return pages_;
    }

    Choice Choose(const rocks::IntVec2& pixel,
                  const VirtualShadowMaskReceiver::Surface& surface) const noexcept override;
    Reading Read(rocks::uint32 light,
                 const VirtualShadowMaskReceiver::Surface& surface) const noexcept override;

private:
    const VirtualShadowLocalMaskScene& scene_;
    const VirtualShadowMaskPages& pages_;
    VirtualShadowMaskReceiver receiver_;
};

} // namespace sandbox
