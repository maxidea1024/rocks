#pragma once

#include <Config/CVarCommand.h>

namespace rocks::detail {

// ActorExtensionSubsystem을 대상으로 도는 콘솔 명령 game.dumpextensions다(Docs/Design/
// ModularGameplay 3.7절).
const cvar::ConsoleCommand& ActorExtensionDumpCommand() noexcept;
Result<void> RegisterActorExtensionCommands(config::ConfigContext& context) noexcept;

} // namespace rocks::detail
