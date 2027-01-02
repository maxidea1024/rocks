#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/ViewDesc.h>

#include "VirtualShadowMaskReceiver.h"
#include "VirtualShadowVisualizeSource.h"

namespace sandbox {

// 가상 그림자 시각화(셰이더 VirtualShadowVisualize.rsf)의 기대색을 CPU에서 구하고 GPU의 그림과
// 견준다. 장치를 쓰지 않는다.
//
// 사용 예(판마다):
//   ok = expected.Compute(mode);
//   const auto difference = expected.Compare(texels, size);
class VirtualShadowVisualizeExpectation {
public:
    // 화소 하나가 갖는 색의 종류다. 시험이 빈 채로 통과하지 않게 센다.
    enum class Meaning : rocks::uint8 {
        Empty,
        Unread,
        Missing,
        Detail,
        Kept,
        Moving,
        Redrawn,
        Coarser
    };
    static constexpr rocks::uint32 MeaningCount = 8;

    struct Difference {
        // 견준 화소와, 그 가운데 다른 것의 수다.
        rocks::uint32 pixels = 0;
        rocks::uint32 different = 0;
        // 처음 다른 화소다.
        rocks::IntVec2 pixel;
        rocks::uint32 actual = 0;
        rocks::uint32 expected = 0;
        rocks::uint32 counts[MeaningCount] = {};
    };

    VirtualShadowVisualizeExpectation(rocks::Allocator& allocator,
                                      const VirtualShadowVisualizeSource& source) noexcept;

    // 할당이 실패하면 거짓이다.
    bool Compute(rocks::render::VirtualShadowVisualization mode) noexcept;

    // actual은 size 크기의 그림(RGBA8)이다. 그리는 크기와 달라도 된다.
    Difference Compare(rocks::Span<const rocks::uint32> actual,
                       const rocks::IntVec2& size) const noexcept;

    // 그리는 크기의 기대색이다. 견주지 않는 화소는 0이다.
    rocks::uint32 ColorAt(const rocks::IntVec2& pixel) const noexcept;

private:
    // 자리 하나와, 숫자의 오차만큼 옮긴 여덟 자리다.
    static constexpr rocks::uint32 Places = 9;

    struct PixelState {
        bool compared = false;
        Meaning meaning = Meaning::Empty;
        rocks::uint32 colors[Places] = {};
    };

    void ComputePixel(rocks::render::VirtualShadowVisualization mode,
                      const rocks::IntVec2& pixel) noexcept;
    // 광원 하나를 읽은 색이다.
    rocks::Vec3d ColorOf(rocks::render::VirtualShadowVisualization mode, rocks::uint32 light,
                         const VirtualShadowMaskReceiver::Surface& surface,
                         Meaning& meaning) const noexcept;

    const VirtualShadowVisualizeSource& source_;
    VirtualShadowMaskReceiver receiver_;
    rocks::Array<PixelState> states_;
};

} // namespace sandbox
