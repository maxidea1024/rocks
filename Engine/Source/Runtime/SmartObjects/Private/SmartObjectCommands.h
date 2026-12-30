#pragma once

#include <Core/Result.h>

namespace rocks {

class World;
struct SmartObjectCommandTarget;

namespace config {
class ConfigContext;
} // namespace config

namespace detail {

// 콘솔 명령 smart_object.*를 등록한다(Docs/Design/SmartObject 8.6절). 오류: 등록 오류 그대로.
Result<void> RegisterSmartObjectCommands(config::ConfigContext& context) noexcept;

// 명령이 target.objects를 다루게 한다. 앞에 묶은 것은 이것을 풀 때 돌아온다. target은 풀 때까지 제
// 자리에 있어야 한다. World에 설정 문맥이 없으면 아무 일도 없다. 명령을 등록하지 않은 문맥이면
// Warning이다.
void BindSmartObjectCommands(const World& world, SmartObjectCommandTarget& target) noexcept;

// 명령이 target.objects를 놓는다. 같은 문맥에서 아직 도는 것 가운데 마지막에 시작한 것으로
// 돌아간다. 묶지 않았으면 아무 일도 없다.
void UnbindSmartObjectCommands(SmartObjectCommandTarget& target) noexcept;

} // namespace detail

} // namespace rocks
