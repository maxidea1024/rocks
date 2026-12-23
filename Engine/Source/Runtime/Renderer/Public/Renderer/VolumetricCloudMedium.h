#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/VolumetricCloudMediumPoint.h>
#include <Renderer/VolumetricCloudMediumUse.h>
#include <Renderer/VolumetricCloudMediumValue.h>

namespace rocks::render {

// 구름 추적의 CPU 참조가 읽는 매질이다. 머티리얼을 CPU로 평가하는 쪽(굽기)이나 식으로 정한
// 매질(시험)이 구현한다.
//
// 예: class HeightCloud final : public VolumetricCloudMedium {
//         Result<void> Sample(VolumetricCloudMediumUse, Span<const VolumetricCloudMediumPoint>
//                             points, Span<VolumetricCloudMediumValue> values) noexcept override {
//             for (usize i = 0; i < points.Size(); ++i) {
//                 values[i].extinction = Vec3d(1.0, 1.0, 1.0) * points[i].normAltitude;
//             }
//
//             return Result<void>::Success();
//         }
//     };
class VolumetricCloudMedium {
public:
    // Sample이 한 번에 받는 점의 최대 수다.
    static constexpr usize MaxPoints = 64;

    VolumetricCloudMedium() noexcept = default;
    virtual ~VolumetricCloudMedium() noexcept = default;

    VolumetricCloudMedium(const VolumetricCloudMedium&) = delete;
    VolumetricCloudMedium& operator=(const VolumetricCloudMedium&) = delete;

    // points마다 값을 values의 같은 자리에 쓴다. 두 길이는 같고 1 이상 MaxPoints 이하다. values는
    // 기본값으로 채워져 온다. 점은 서로 관계없는 자리일 수 있다. 오류를 돌려주면 추적이 거기서
    // 멈추고 그 오류를 낸다. 한 객체를 여러 스레드가 함께 부르지 않는다.
    virtual Result<void> Sample(VolumetricCloudMediumUse use,
                                Span<const VolumetricCloudMediumPoint> points,
                                Span<VolumetricCloudMediumValue> values) noexcept = 0;
};

} // namespace rocks::render
