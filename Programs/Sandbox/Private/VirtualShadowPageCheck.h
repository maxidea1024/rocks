#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Shared/VirtualShadowPageLayout.h>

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
    // 페이지 기록의 상태 word(VirtualShadowRecordState)다.
    rocks::uint32 state = 0;
    // 받는 곳 mask로 거른 층에서 그렸다고 믿을 칸의 bit(y × 8 + x)다. 나머지 칸은 견주지 않는다.
    rocks::uint64 cells = rocks::NumericLimits<rocks::uint64>::Max();
    // 이 프레임에 요청한 페이지다.
    bool requested = true;

    // 페이지의 texel (x, y)를 견줄 수 있는가다.
    bool IsLit(rocks::uint32 x, rocks::uint32 y) const noexcept {
        using namespace rocks::render::virtual_shadow_layout;
        const rocks::uint32 cell = y / VirtualShadowMaskCellTexels * VirtualShadowMaskCells +
                                   x / VirtualShadowMaskCellTexels;
        return (cells >> cell & 1u) != 0;
    }

    // 비었을 때의 깊이다. 어떤 깊이보다도 크다.
    static constexpr double Empty = rocks::NumericLimits<double>::Max();

    // 풀의 값(float bit)이 가리키는 z(cm, 광원에서 멀수록 크다)다. 0이면 Empty다.
    double DepthOf(rocks::uint32 word) const noexcept;

    // texel (x, y)의 z다.
    double DepthAt(rocks::uint32 x, rocks::uint32 y) const noexcept {
        return DepthOf(texels[rocks::usize{y} * rowTexels + x]);
    }
};

// VirtualShadowTestStage::VisitPages가 풀의 페이지마다 부른다.
class VirtualShadowPageCheck {
public:
    virtual void Check(const VirtualShadowTestPage& page) noexcept = 0;

protected:
    ~VirtualShadowPageCheck() = default;
};

} // namespace sandbox
