#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Sky/BakeSkyBackdrop.h>

namespace rocks::ignis {

// 하늘 광선 하나의 결과다. cube의 값은 radiance + transmittance × (뒤의 하늘)이다.
struct BakeSkySample {
    // 먼 표면과 그 앞의 매질이 낸 휘도다.
    Vec3 radiance;
    // 뒤의 하늘이 남는 몫이다. sky 재질이 아닌 불투명한 표면에 닿았으면 0이다.
    Vec3 transmittance{1.0f, 1.0f, 1.0f};
    // 뒤의 하늘이 sky 재질이면 그 자리다. 아니면 IsHit()이 거짓이고 뒤의 하늘은 대기다.
    BakeSkyBackdrop backdrop;
    // 반투명 층이 넘친 광선 수다(IGN022).
    uint32 overflowRays = 0;
    // 거짓이면 음수·무한·NaN이 나와 버리는 표본이다(IGN020). 다른 칸은 쓰지 않는다.
    bool isValid = true;
};

} // namespace rocks::ignis
