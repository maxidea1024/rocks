#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::plant {

// 뼈대가 어긴 규칙이다(Docs/Design/Foliage 15.2절의 PS1–PS6).
enum class PlantSkeletonFault : uint8 {
    None,
    TooLarge,
    // 점이나 성장 자료에 비유한 값이 있거나 굵기, 길이가 음수다.
    BadValue,
    // growth의 길이가 points와 다르다.
    GrowthSize,
    // 0이거나, 겹치거나, 다음 번호보다 작지 않은 눈 번호와 가지 번호다.
    BadNumber,
    // 가지의 구간이 비었거나 이어지지 않거나 없는 점을 가리킨다.
    BadRange,
    // 없는 부모이거나 부모를 따라가면 돌아온다.
    BadParent,
    // 식물 번호나 세대가 부모와 맞지 않는다. 또는 식물 하나에 줄기가 둘이다.
    BadPlant,
    // 첫 점이 부모의 점이 아니거나, 그 밖의 점을 다른 가지와 나눠 쓴다.
    BadSharing,
    // 어느 가지에도 들지 않은 점이 있다.
    LoosePoint
};

// 영어 문구다. None이면 빈 글이다. 정적 data다.
ROCKS_PLANTGRAPHTOOLS_API StringView PlantSkeletonFaultMessage(PlantSkeletonFault fault) noexcept;

} // namespace rocks::plant
