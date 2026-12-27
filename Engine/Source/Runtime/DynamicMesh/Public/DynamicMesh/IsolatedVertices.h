#pragma once

#include <Base/Types.h>

namespace rocks {

// 삼각형을 떼어 낸 뒤 삼각형이 하나도 남지 않은 정점을 어떻게 할지다.
enum class IsolatedVertices : uint8 {
    Remove,
    Keep
};

} // namespace rocks
