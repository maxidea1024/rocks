#pragma once

#include <Core/Result.h>

namespace rocks {

class SmartObjectSubsystem;
class World;

namespace config {
class ConfigContext;
} // namespace config

namespace detail {

// 콘솔 명령 smart_object.*를 등록한다(Docs/Design/SmartObject 8.6절). 오류: 등록 오류 그대로.
Result<void> RegisterSmartObjectCommands(config::ConfigContext& context) noexcept;

// 명령이 objects를 다루게 한다. 앞에 묶은 것이 있으면 바뀐다. objects가 사라지기 전에
// UnbindSmartObjectCommands를 부른다. World에 설정 문맥이 없거나 명령을 등록하지 않았으면 아무 일도
// 없다.
void BindSmartObjectCommands(const World& world, SmartObjectSubsystem& objects) noexcept;

// 명령이 objects를 놓는다. 다른 것이 묶여 있으면 그대로 둔다.
void UnbindSmartObjectCommands(const World& world, SmartObjectSubsystem& objects) noexcept;

} // namespace detail

} // namespace rocks
