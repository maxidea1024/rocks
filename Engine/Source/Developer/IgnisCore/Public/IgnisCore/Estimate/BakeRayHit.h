#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 막는 표면이 없을 때의 BakeRayHit::instance 값이다.
inline constexpr uint32 BakeNoHit = NumericLimits<uint32>::Max();

// 가장 가까운 hit과 그 앞 반투명 층의 합이다(Docs/Design/Ignis 14.10.8절).
struct BakeRayHit {
    bool IsHit() const noexcept {
        return instance != BakeNoHit;
    }

    uint32 instance = BakeNoHit;
    uint32 triangle = 0;
    float weightB = 0.0f;
    float weightC = 0.0f;
    float distance = 0.0f;
    // hit(없으면 광선 끝)보다 앞에 있는 층의 투과율 곱과 발광 합이다.
    Vec3 transmittance{1.0f, 1.0f, 1.0f};
    Vec3 emission;
    // 앞의 층이 BakeMaxLayers를 넘었다. transmittance는 0이다(IGN022로 센다).
    bool isOverflow = false;
};

} // namespace rocks::ignis
