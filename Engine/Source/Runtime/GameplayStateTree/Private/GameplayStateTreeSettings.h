#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 이 모듈의 콘솔 영역 `state_tree`와 CVar를 등록한다(Docs/Design/StateTree 12.3절). 모듈의
// RegisterSettings가 부른다. 다시 불러도 된다. 오류: 등록 오류 그대로.
ROCKS_GAMEPLAYSTATETREE_API Result<void>
RegisterGameplayStateTreeSettings(config::ConfigContext& context) noexcept;

// 컴포넌트가 할 일 없는 tree의 Tick을 끄거나 늦추는지다(CVar
// state_tree.component.scheduled_tick_enabled — Docs/Design/StateTree 12.6절).
ROCKS_GAMEPLAYSTATETREE_API bool IsStateTreeScheduledTickEnabled() noexcept;

} // namespace rocks
