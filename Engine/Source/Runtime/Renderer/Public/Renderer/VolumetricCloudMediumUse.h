#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 구름 매질을 읽는 쪽이 필요로 하는 값이다. Full은 모든 값, Extinction은 보수 밀도와 소멸만이다
// (그림자·지면·그림자 맵의 점). Extinction이면 매질은 나머지 값을 채우지 않아도 된다.
enum class VolumetricCloudMediumUse : uint8 {
    Full,
    Extinction
};

} // namespace rocks::render
