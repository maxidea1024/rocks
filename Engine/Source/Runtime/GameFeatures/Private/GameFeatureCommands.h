#pragma once

#include <Config/CVar.h>

namespace rocks {

class GameFeatureSubsystem;

namespace detail {

// 콘솔 명령 `game.listfeatures`·`game.setfeature`를 등록한다. 오류는 ConfigContext::Register와
// 같다.
Result<void> RegisterGameFeatureCommands(config::ConfigContext& context) noexcept;

// 두 명령의 대상을 묶고 푼다. 명령을 등록하지 않은 문맥이면 NotFound다. 푸는 쪽은 features가 묶여
// 있을 때만 푼다.
Result<void> BindGameFeatureCommands(config::ConfigContext& context,
                                     GameFeatureSubsystem& features) noexcept;
void UnbindGameFeatureCommands(config::ConfigContext& context,
                               GameFeatureSubsystem& features) noexcept;

} // namespace detail
} // namespace rocks
