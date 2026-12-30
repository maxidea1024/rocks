#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 표면의 값을 읽는 목적이다. 굽기용 배율(diffuseBoost·emissiveBoost)과
// useEmissiveForStaticLighting은 화면의 값이 아니라 조명에 주는 몫이다.
enum class BakeSurfaceView : uint8 {
    // 반사된 빛을 모은다. 배율을 곱하고, 발광을 조명으로 쓰지 않는 표면의 발광은 0이다.
    Baked = 0,
    // 화면에 보이는 값이다(하늘 capture의 첫 표면). 배율이 없다.
    Visible = 1,
};

} // namespace rocks::ignis
