#pragma once

#include <Base/Types.h>

namespace rocks::net {

// NetServerLevels에 등록한 레벨 하나다. 뺀 뒤에는 옛 번호가 된다.
struct NetServerLevelId {
    uint32 number = 0; // 0이면 null이다
    uint32 serial = 0;

    bool IsNull() const noexcept {
        return number == 0;
    }

    friend bool operator==(const NetServerLevelId&, const NetServerLevelId&) noexcept = default;
};

} // namespace rocks::net
