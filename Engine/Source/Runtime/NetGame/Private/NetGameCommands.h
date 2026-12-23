#pragma once

#include <Config/CVarCommand.h>
#include <Core/Containers/Span.h>

// NetHost를 대상으로 도는 콘솔 명령이다(Docs/Design/GameNetworking 5.11.5절).
namespace rocks::net::net_game_detail {

Result<void> RegisterCommands(config::ConfigContext& context) noexcept;
// 등록한 명령 모두다. 묶고 푸는 쪽이 쓴다.
Span<const cvar::ConsoleCommand* const> Commands() noexcept;

} // namespace rocks::net::net_game_detail
