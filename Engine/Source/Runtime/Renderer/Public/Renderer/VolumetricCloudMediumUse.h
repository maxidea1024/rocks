#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 구름 매질을 읽는 쪽이 필요로 하는 값이다.
enum class VolumetricCloudMediumUse : uint8 {
    // 모든 값이다. 보수 밀도가 0 이하인 점은 그 값만 채워도 된다.
    Full,
    // 보수 밀도와 소멸만이다(그림자·지면·그림자 맵의 점).
    Extinction,
    // 광선마다 한 번 읽는 위상과 다중 산란 배율이다. 카메라 앞의 점이라 매질이 없는 자리일 수 있다.
    // 셰이더는 그래도 값을 읽으므로 보수 밀도와 관계없이 채운다.
    RayValues
};

} // namespace rocks::render
