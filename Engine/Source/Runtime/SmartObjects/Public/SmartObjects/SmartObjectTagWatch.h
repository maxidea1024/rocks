#pragma once

#include <Base/Types.h>
#include <SmartObjects/SmartObjectHandle.h>

namespace rocks {

// 태그가 바뀌면 조건의 캐시를 지우는 구독 하나다(Docs/Design/SmartObject 4.8절).
// SmartObjectSubsystem::WatchTags·WatchSlotTags가 주고 UnwatchTags로 푼다.
struct SmartObjectTagWatch {
    constexpr bool IsSet() const noexcept {
        return id != 0;
    }

    SmartObjectHandle object;
    // 객체 안에서 겹치지 않는 번호다. 0은 빈 값이다.
    uint32 id = 0;
};

} // namespace rocks
