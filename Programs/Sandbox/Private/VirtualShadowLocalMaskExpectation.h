#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/VirtualShadowMaskBits.h>
#include <Renderer/VirtualShadowMaskGpu.h>

#include "VirtualShadowLocalMaskScene.h"
#include "VirtualShadowMaskReceiver.h"

namespace sandbox {

// 지역 광원의 가상 그림자 화면 마스크의 기대값을 CPU에서 구한다(셰이더 VirtualShadowLocalMask.rsf).
// 광선은 Renderer/VirtualShadowLocalRays.h, 묶는 규칙은 Renderer/VirtualShadowMaskBits.h의 식이다.
// 장치를 쓰지 않는다.
//
// 화소의 자리마다 나올 수 있는 4 bit 값의 모임을 구한다: 광선을 끝까지 쏜 값, 이웃한 화소들이 함께
// 일찍 끝냈을 때의 값, float의 반올림만큼 자리를 옮긴 값이다.
//
// 사용 예:
//   VirtualShadowLocalMaskExpectation expected(allocator, scene);
//   if (expected.Compute(settings)) {
//       const auto result = expected.Compare(maskTexels);
//   }
class VirtualShadowLocalMaskExpectation {
public:
    using Packed = rocks::render::virtual_shadow_mask::Packed;

    // pass에 준 값이다(render::VirtualShadowMaskInputs의 같은 이름).
    struct Settings {
        rocks::render::VirtualShadowRayCounts counts;
        double screenRayLength = 0.015;
        rocks::uint32 noiseFrame = 0;
    };

    struct Difference {
        // 광원이 화소를 비추는 자리의 수다.
        rocks::uint32 values = 0;
        // 나올 수 없는 값인 자리의 수다.
        rocks::uint32 different = 0;
        // 0이어야 하는데(빛을 받지 않거나 쓰지 않는 자리) 아닌 자리의 수다. different와 따로 센다.
        rocks::uint32 unreceived = 0;
        // 일부 광선만 막힌 자리의 수다.
        rocks::uint32 partial = 0;
        // 광원이 열여섯을 넘은 화소의 수다.
        rocks::uint32 crowded = 0;
        // 비추는 자리들의 평균의 차이다.
        double meanDifference = 0.0;
        // 처음 다른 자리다.
        rocks::IntVec2 pixel;
        rocks::uint32 slot = 0;
        rocks::uint32 actual = 0;
        rocks::uint32 expected = 0;
    };

    VirtualShadowLocalMaskExpectation(rocks::Allocator& allocator,
                                      const VirtualShadowLocalMaskScene& scene) noexcept;

    // 할당이 실패하면 거짓이다.
    bool Compute(const Settings& settings) noexcept;

    // 값은 ViewWidth × ViewHeight다.
    Difference Compare(rocks::Span<const Packed> actual) const noexcept;

    // 광선을 끝까지 쏘고 자리를 옮기지 않은 값이다.
    rocks::Span<const Packed> Values() const noexcept {
        return values_.View();
    }

private:
    // 옮겨 보는 자리의 수다. 첫째는 옮기지 않은 것이다.
    static constexpr rocks::uint32 Places = 5;
    static constexpr rocks::uint32 Slots = rocks::render::virtual_shadow_mask::Slots;

    // 화소의 자리 하나다.
    struct SlotState {
        // 나올 수 있는 4 bit 값마다 bit 하나다. 0이면 자리의 값이 0이어야 한다.
        rocks::uint16 accepted = 0;
        // 판정의 경계에 있어 견주지 않는다.
        bool uncertain = false;
        bool partial = false;
    };

    // 나올 수 있는 값(양자화하기 전)과 광선의 결과다.
    struct Traced {
        double full = 0.0;
        // 일찍 끝낸 값이다. 없으면 음수다.
        double early[rocks::render::VirtualShadowMaxRays + 1] = {};
        rocks::uint32 blocked = 0;
    };

    enum class Reach : rocks::uint8 {
        No,
        Yes,
        Uncertain
    };

    void ComputePixel(const Settings& settings, const rocks::IntVec2& pixel) noexcept;
    // 광원이 화소를 비추는가다.
    Reach Receives(rocks::uint32 light,
                   const VirtualShadowMaskReceiver::Surface& surface) const noexcept;
    void ComputeSlot(const Settings& settings, const rocks::IntVec2& pixel, rocks::uint32 slot,
                     rocks::uint32 light, VirtualShadowMaskReceiver::Surface surface) noexcept;
    Traced Trace(const Settings& settings, const rocks::IntVec2& pixel, rocks::uint32 slot,
                 rocks::uint32 light,
                 const VirtualShadowMaskReceiver::Surface& surface) const noexcept;

    const VirtualShadowLocalMaskScene& scene_;
    VirtualShadowMaskReceiver receiver_;
    rocks::Array<Packed> values_;
    // 화소마다 Slots개다.
    rocks::Array<SlotState> states_;
    // 화소마다의 자리의 수다. 열여섯을 넘을 수 있다. 칸의 경계에 있는 화소는 Skipped다.
    rocks::Array<rocks::uint32> counts_;
};

} // namespace sandbox
