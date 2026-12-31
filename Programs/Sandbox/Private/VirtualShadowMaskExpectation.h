#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/VirtualShadowMaskGpu.h>
#include <Renderer/VirtualShadowRays.h>

#include "VirtualShadowMaskScene.h"

namespace sandbox {

// 가상 그림자 화면 마스크의 기대값을 CPU에서 구한다(셰이더 VirtualShadowDirectionalMask.rsf).
// 광선은 Renderer/VirtualShadowRays.h의 식이다. 장치를 쓰지 않는다.
//
// 셰이더는 이웃한 화소들의 광선이 모두 같은 답이면 일찍 끝낸다. 어느 화소들이 묶이는지는 장치마다
// 달라서, 일찍 끝냈을 때 나올 수 있는 값도 맞는 것으로 본다. 또 방향광의 맵은 깊이의 범위가 넓어서
// float의 반올림이 texel 크기의 몇 분의 일이 된다. 화소의 자리를 그만큼 옮겨서 나오는 값도 맞는
// 것으로 본다.
//
// 사용 예:
//   VirtualShadowMaskExpectation expected(allocator, scene);
//   if (expected.Compute(light, layer, settings)) {
//       const auto result = expected.Compare(maskValues);
//   }
class VirtualShadowMaskExpectation {
public:
    // pass에 준 값이다(render::VirtualShadowMaskInputs의 같은 이름).
    struct Settings {
        rocks::render::VirtualShadowRayCounts counts;
        double sourceAngleScale = 1.0;
        double screenRayLength = 0.015;
        rocks::uint32 noiseFrame = 0;
    };

    struct Difference {
        // 그림자를 받는 화소의 수다.
        rocks::uint32 pixels = 0;
        // 기대값과 다른 화소와, 그 가운데 그림자를 받지 않는 화소의 수다. 뒤쪽은 0이어야 한다.
        rocks::uint32 different = 0;
        rocks::uint32 unreceived = 0;
        // 일부 광선만 막힌 화소의 수다.
        rocks::uint32 partial = 0;
        // 그림의 평균의 차이다.
        double meanDifference = 0.0;
        // 가장 크게 다른 화소다.
        rocks::IntVec2 worst;
        double worstActual = 0.0;
        double worstExpected = 0.0;
    };

    VirtualShadowMaskExpectation(rocks::Allocator& allocator,
                                 const VirtualShadowMaskScene& scene) noexcept;

    // layer는 마스크에서 광원의 자리다. 할당이 실패하면 거짓이다.
    bool Compute(rocks::uint32 light, rocks::uint32 layer, const Settings& settings) noexcept;

    // 값은 ViewWidth × ViewHeight다.
    Difference Compare(rocks::Span<const float> actual) const noexcept;

    // 광선을 끝까지 쏘고 자리를 옮기지 않은 값이다.
    rocks::Span<const float> Values() const noexcept {
        return full_.View();
    }

private:
    // 옮겨 보는 자리의 수다. 첫째는 옮기지 않은 것이다.
    static constexpr rocks::uint32 Places = 5;

    struct Surface {
        rocks::Vec3d position;
        rocks::Vec3d normal;
        rocks::uint32 shadingModel = 0;
        double viewDepth = 0.0;
        // 두께로 읽는 표면이 아니면 음수다.
        double opacity = -1.0;
    };

    struct PixelState {
        bool received = false;
        // 판정의 경계에 있어 어느 쪽이어도 되는 화소다.
        bool uncertain = false;
        rocks::uint32 blocked = 0;
    };

    bool LoadSurface(const rocks::IntVec2& pixel, Surface& out) const noexcept;
    void FindPlaces(rocks::uint32 light, const Surface& surface,
                    rocks::Vec3d (&out)[Places]) const noexcept;
    float DepthAt(const rocks::IntVec2& pixel) const noexcept;
    // 화면의 깊이를 따라 막히지 않고 갈 수 있는 거리다.
    double ScreenReach(const rocks::Vec3d& position, const rocks::Vec3d& direction, double reach,
                       double stepNoise) const noexcept;
    double Noise(const rocks::IntVec2& pixel, rocks::uint32 layer, rocks::uint32 index,
                 rocks::uint32 frame) const noexcept;
    double Finish(rocks::uint32 light, const Surface& surface, double visibility,
                  double distance) const noexcept;
    void ComputePixel(rocks::uint32 light, rocks::uint32 layer, const Settings& settings,
                      const rocks::IntVec2& pixel) noexcept;
    // 나올 수 있는 값 rays_ + 2개를 out에 쓴다: 끝까지 쏜 값, 첫 광선이 빗나가 끝낸 값, 앞의 n개가
    // 모두 막혀 끝낸 값. 나올 수 없는 값은 음수다. 막힌 광선의 수를 돌려준다.
    rocks::uint32 TracePixel(rocks::uint32 light, rocks::uint32 layer, const Settings& settings,
                             const rocks::IntVec2& pixel, const Surface& surface,
                             float* out) const noexcept;

    const VirtualShadowMaskScene& scene_;
    rocks::uint32 rays_ = 0;
    rocks::Array<float> full_;
    // 화소마다, 옮긴 자리마다 TracePixel의 값이다.
    rocks::Array<float> accepted_;
    rocks::Array<PixelState> states_;
};

} // namespace sandbox
