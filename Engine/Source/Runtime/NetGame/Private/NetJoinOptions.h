#pragma once

#include <NetSession/NetSessionMessages.h>

namespace rocks::net {

// 접속 옵션은 "?key=value"로 이어져 게임에 간다. 다른 옵션을 끼워 넣을 수 없는 글인지다.
inline bool IsNetJoinOption(const NetSessionOption& option) noexcept {
    return !option.key.Contains("?") && !option.key.Contains("=") && !option.value.Contains("?");
}

} // namespace rocks::net
