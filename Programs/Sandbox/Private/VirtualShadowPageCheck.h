#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Renderer/VirtualShadowMapList.h>

namespace sandbox {

// 가상 그림자의 풀에서 읽은 페이지 하나의 층 하나다. 부르는 동안만 살아 있다.
struct VirtualShadowTestPage {
    const rocks::render::VirtualShadowMap& map;
    rocks::uint32 mip = 0;
    // 맵의 그 mip에서 페이지의 자리다.
    rocks::IntVec2 page;
    rocks::uint32 layer = 0;
    // 페이지의 왼쪽 위 texel이고 다음 줄은 rowTexels 뒤다. 값은 float bit(0이면 비었다)다.
    const rocks::uint32* texels = nullptr;
    rocks::usize rowTexels = 0;
    // 페이지 기록의 상태 word(VirtualShadowRecordState)다.
    rocks::uint32 state = 0;
};

// VirtualShadowTestStage::VisitPages가 풀의 페이지마다 부른다.
class VirtualShadowPageCheck {
public:
    virtual void Check(const VirtualShadowTestPage& page) noexcept = 0;

protected:
    ~VirtualShadowPageCheck() = default;
};

} // namespace sandbox
