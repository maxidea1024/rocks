#pragma once

#include <Base/Types.h>

namespace rocks {

// 게시한 판(PublishedLevelLighting)이 등록부에 올라왔는지다(Docs/Design/Ignis 14.20.6절 "끄기").
enum class PublishedLightingState : uint8 {
    // 읽는 중이거나, 옛 판을 둔 채 새 판이 생기기를 기다린다.
    Waiting,
    // 그 판이 올라 있다.
    Registered,
    // 오지 않는다: 읽기에 실패했거나, 너무 오래 기다렸거나, Level이나 자료가 없거나, 다른 판으로
    // 바뀌었다.
    Missing
};

} // namespace rocks
