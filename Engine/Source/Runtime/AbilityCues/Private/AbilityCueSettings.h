#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 이 모듈의 CVar를 등록한다(Docs/Design/Abilities 8.5절). 모듈의 RegisterSettings가 설정 파일을
// 읽기 전에 부른다. 오류: 등록 오류 그대로.
Result<void> RegisterAbilityCueSettings(config::ConfigContext& context) noexcept;

// 에셋을 기다리는 한 번짜리 연출을 버리는 시간이다(CVar game.abilities.cue_max_delay_ms).
double AbilityCueMaxDelayMilliseconds() noexcept;

} // namespace rocks
