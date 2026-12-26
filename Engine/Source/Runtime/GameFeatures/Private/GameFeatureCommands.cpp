#include "GameFeatureCommands.h"

#include <Config/ConfigContext.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <GameFeatures/GameFeatureSubsystem.h>

namespace rocks::detail {
namespace {

Result<void> RunListGameFeatures(cvar::CommandContext& context) noexcept {
    const auto* features = context.Target<GameFeatureSubsystem>();
    if (features == nullptr) {
        return context.Write("no engine with game features is running\n");
    }

    StringBuilder<> text(context.GetAllocator());
    if (auto described = features->Describe(text); !described) {
        return described;
    }

    return context.Write(text.View().IsEmpty() ? StringView("there are no game features\n")
                                               : text.View());
}

// arguments는 `<이름> <상태>`다(명령은 마지막 인자만 글로 받는다).
Result<void> RunSetGameFeature(cvar::CommandContext& context, StringView arguments) noexcept {
    auto* features = context.Target<GameFeatureSubsystem>();
    if (features == nullptr) {
        return context.Write("no engine with game features is running\n");
    }

    StringView feature;
    StringView stateName;
    Optional<GameFeatureState> state;
    if (arguments.TrimAscii().Split(" ", feature, stateName)) {
        state = ParseGameFeatureState(stateName.TrimAscii());
    }

    if (!state.HasValue()) {
        return context.Write(
            "usage: game.setfeature <name> <Installed|Registered|Loaded|Active>\n");
    }

    auto asked = features->SetTargetState(feature, state.Value());
    StringBuilder<> text(context.GetAllocator());
    auto written = asked ? text.TryAppendFormat("{} goes to {}\n", feature,
                                                GameFeatureStateName(state.Value()))
                         : text.TryAppendFormat("{} cannot go to {} ({})\n", feature,
                                                GameFeatureStateName(state.Value()),
                                                ErrorCodeName(asked.Error()));
    if (!written) {
        return written;
    }

    return context.Write(text.View());
}

constinit cvar::ConsoleCommand ListGameFeaturesCommand =
    cvar::Command<&RunListGameFeatures>("game.listfeatures")
        .Help("Print the game features, their states and what keeps them there");

constinit cvar::ConsoleCommand SetGameFeatureCommand =
    cvar::Command<&RunSetGameFeature>("game.setfeature")
        .Help("Turn a game feature on or off: game.setfeature <name> "
              "<Installed|Registered|Loaded|Active>")
        .Cheat();

} // namespace

Result<void> RegisterGameFeatureCommands(config::ConfigContext& context) noexcept {
    return context.Register(ListGameFeaturesCommand, SetGameFeatureCommand);
}

Result<void> BindGameFeatureCommands(config::ConfigContext& context,
                                     GameFeatureSubsystem& features) noexcept {
    if (auto bound = context.BindCommand(ListGameFeaturesCommand, features); !bound) {
        return bound;
    }

    return context.BindCommand(SetGameFeatureCommand, features);
}

void UnbindGameFeatureCommands(config::ConfigContext& context,
                               GameFeatureSubsystem& features) noexcept {
    // 묶지 못했으면 그대로 지나간다.
    (void)context.UnbindCommand(ListGameFeaturesCommand, features);
    (void)context.UnbindCommand(SetGameFeatureCommand, features);
}

} // namespace rocks::detail
