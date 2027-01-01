#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Renderer/VirtualShadowMapList.h>

namespace sandbox {

// 직교 깊이를 그리며 float로 잃는 정밀도다. 맵의 깊이 범위(VirtualShadowProjection::depthRange)에
// 곱하면 cm다. 담는 값은 0.5 둘레라 반올림 한 번이 2^-25까지다. 맵의 원점, 정점의 덧셈 셋, 보간의
// 덧셈 둘, 지형을 미는 뺄셈까지 일곱 번이고, 값 하나의 폭은 depthRange의 두 배다.
inline constexpr double VirtualShadowTestDepthShare = 7.0 / (1u << 24);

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
};

// VirtualShadowTestStage::VisitPages가 풀의 페이지마다 부른다.
class VirtualShadowPageCheck {
public:
    virtual void Check(const VirtualShadowTestPage& page) noexcept = 0;

protected:
    ~VirtualShadowPageCheck() = default;
};

} // namespace sandbox
