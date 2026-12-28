#pragma once

#include <Base/Types.h>

namespace rocks {

// 대상 사슬에 짝지을 원본 사슬을 찾는 방식이다(MapRetargetChains — UE EAutoMapChainType).
enum class RetargetChainMatch : uint8 {
    // 이름이 같은 사슬이다. 없으면 짝을 비운다.
    SameName,
    // 이름이 가장 비슷한 사슬이다. 비슷한 것이 없으면 원래의 짝을 둔다.
    SimilarName,
    // 짝을 비운다.
    None,
};

} // namespace rocks
