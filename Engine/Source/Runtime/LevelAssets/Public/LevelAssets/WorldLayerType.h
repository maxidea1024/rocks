#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 월드 층의 쓰임이다(UE EDataLayerType — Docs/Design/WorldStreaming 2.4.1절).
ROCKS_ENUM()
enum class WorldLayerType : uint8 {
    // 실행 중 상태가 있다(셀을 층마다 나누고 게임이 켜고 끈다).
    Runtime = 0,
    // 편집 정리용이다(쿠킹이 무시한다).
    Editor = 1
};

} // namespace rocks
