#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

namespace detail {

class AbilityConsole;

// 콘솔 명령과 치트 CVar game.abilities.*를 등록한다(Docs/Design/Abilities 11.1.2절). 모듈의
// RegisterSettings가 부르고 시험도 부른다. 오류: 등록 오류 그대로.
ROCKS_ABILITIES_API Result<void> RegisterAbilityCommands(config::ConfigContext& context) noexcept;

// 명령이 console을 다루게 한다. 앞에 묶은 것이 있으면 바뀐다. console이 사라지기 전에
// UnbindAbilityCommands를 부른다. 오류: 등록하지 않은 문맥이면 NotFound.
ROCKS_ABILITIES_API Result<void> BindAbilityCommands(config::ConfigContext& context,
                                                     AbilityConsole& console) noexcept;

// 명령이 console을 놓는다. 다른 것이 묶여 있으면 그대로 둔다.
ROCKS_ABILITIES_API void UnbindAbilityCommands(config::ConfigContext& context,
                                               AbilityConsole& console) noexcept;

// 비용(대기)을 보지도 내지도 않는 치트가 켜져 있는지다(ABD18).
bool IgnoresAbilityCost() noexcept;
bool IgnoresAbilityCooldown() noexcept;

} // namespace detail
} // namespace rocks
