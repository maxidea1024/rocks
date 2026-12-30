#include "ActorExtensionCommands.h"

#include <Config/ConfigContext.h>
#include <Core/Text/StringBuilder.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>

namespace rocks::detail {
namespace {

Result<void> RunActorExtensionDump(cvar::CommandContext& context) noexcept {
    const auto* extensions = context.Target<ActorExtensionSubsystem>();
    if (extensions == nullptr) {
        return context.Write("no game is running\n");
    }

    StringBuilder<> text(context.GetAllocator());
    auto described = extensions->Describe(text);
    return described ? context.Write(text.View()) : Result<void>::Failure(described.Error());
}

constinit cvar::ConsoleCommand DumpCommand =
    cvar::Command<&RunActorExtensionDump>("game.dumpextensions")
        .Help("Print the component requests, extension handlers and receiving actors");

} // namespace

const cvar::ConsoleCommand& ActorExtensionDumpCommand() noexcept {
    return DumpCommand;
}

Result<void> RegisterActorExtensionCommands(config::ConfigContext& context) noexcept {
    return context.Register(DumpCommand);
}

} // namespace rocks::detail
