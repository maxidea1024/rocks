#pragma once

namespace rocks::detail {

// 감시 함수 하나가 아직 살아 있는지다. 목록이 쥐고 handle은 약하게 가리킨다.
struct AbilityWatchFlag {
    bool active = true;
};

} // namespace rocks::detail
