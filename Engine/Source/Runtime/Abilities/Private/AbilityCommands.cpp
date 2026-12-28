#include "AbilityCommands.h"

#include "AbilityConsole.h"

#include <Config/CVar.h>
#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::detail {

namespace {

// 묶인 콘솔에 run(console, text)를 시키고 그 글을 쓴다.
template <class Run>
Result<void> RunOnConsole(cvar::CommandContext& context, const Run& run) noexcept {
    auto* const console = context.Target<AbilityConsole>();
    if (console == nullptr) {
        return context.Write("no game is running\n");
    }

    StringBuilder<> text(context.GetAllocator());
    run(*console, static_cast<StringBuilderBase&>(text));
    auto written = text.Status();
    return written ? context.Write(text.View()) : Move(written);
}

Result<void> RunListAbilities(cvar::CommandContext& context) noexcept {
    return RunOnConsole(context, [](AbilityConsole& console, StringBuilderBase& out) noexcept {
        console.List(out);
    });
}

Result<void> RunDumpAbilities(cvar::CommandContext& context, StringView actor) noexcept {
    return RunOnConsole(context, [&](AbilityConsole& console, StringBuilderBase& out) noexcept {
        console.Dump(actor, out);
    });
}

Result<void> RunWhyAbility(cvar::CommandContext& context, StringView ability,
                           StringView actor) noexcept {
    return RunOnConsole(context, [&](AbilityConsole& console, StringBuilderBase& out) noexcept {
        console.Why(ability, actor, out);
    });
}

Result<void> RunGiveAbility(cvar::CommandContext& context, StringView asset,
                            StringView arguments) noexcept {
    return RunOnConsole(context, [&](AbilityConsole& console, StringBuilderBase& out) noexcept {
        console.Give(asset, arguments, out);
    });
}

Result<void> RunActivateAbility(cvar::CommandContext& context, StringView ability,
                                StringView actor) noexcept {
    return RunOnConsole(context, [&](AbilityConsole& console, StringBuilderBase& out) noexcept {
        console.Activate(ability, actor, out);
    });
}

Result<void> RunCancelAbility(cvar::CommandContext& context, StringView ability,
                              StringView actor) noexcept {
    return RunOnConsole(context, [&](AbilityConsole& console, StringBuilderBase& out) noexcept {
        console.Cancel(ability, actor, out);
    });
}

Result<void> RunApplyEffect(cvar::CommandContext& context, StringView asset,
                            StringView arguments) noexcept {
    return RunOnConsole(context, [&](AbilityConsole& console, StringBuilderBase& out) noexcept {
        console.Apply(asset, arguments, out);
    });
}

Result<void> RunRemoveEffect(cvar::CommandContext& context, StringView effect,
                             StringView actor) noexcept {
    return RunOnConsole(context, [&](AbilityConsole& console, StringBuilderBase& out) noexcept {
        console.Remove(effect, actor, out);
    });
}

Result<void> RunSetAttribute(cvar::CommandContext& context, StringView attribute, float value,
                             StringView actor) noexcept {
    return RunOnConsole(context, [&](AbilityConsole& console, StringBuilderBase& out) noexcept {
        console.SetAttribute(attribute, value, actor, out);
    });
}

constinit cvar::ConsoleCommand ListAbilitiesCommand =
    cvar::Command<&RunListAbilities>("game.abilities.list")
        .Help("Print the actors that have an ability system");

constinit cvar::ConsoleCommand DumpAbilitiesCommand =
    cvar::Command<&RunDumpAbilities>("game.abilities.dump")
        .Help("Print the attributes, effects, abilities and tags of an actor: "
              "game.abilities.dump [actor]. The actor is Hero#12, #12 or Hero; without it the "
              "first local player is used");

constinit cvar::ConsoleCommand WhyAbilityCommand =
    cvar::Command<&RunWhyAbility>("game.abilities.why")
        .Help("Print what keeps an ability from starting: game.abilities.why <ability> [actor]. "
              "The ability is its number or a part of its name");

constinit cvar::ConsoleCommand GiveAbilityCommand =
    cvar::Command<&RunGiveAbility>("game.abilities.give")
        .Help("Give an ability to an actor: game.abilities.give <asset path> [level] [actor]")
        .Cheat();

constinit cvar::ConsoleCommand ActivateAbilityCommand =
    cvar::Command<&RunActivateAbility>("game.abilities.activate")
        .Help("Start an ability: game.abilities.activate <ability> [actor]")
        .Cheat();

constinit cvar::ConsoleCommand CancelAbilityCommand =
    cvar::Command<&RunCancelAbility>("game.abilities.cancel")
        .Help("Cancel a running ability: game.abilities.cancel <ability> [actor]")
        .Cheat();

constinit cvar::ConsoleCommand ApplyEffectCommand =
    cvar::Command<&RunApplyEffect>("game.abilities.apply")
        .Help("Apply an effect to an actor: game.abilities.apply <asset path> [level] [actor]")
        .Cheat();

constinit cvar::ConsoleCommand RemoveEffectCommand =
    cvar::Command<&RunRemoveEffect>("game.abilities.remove")
        .Help("Remove an effect from an actor: game.abilities.remove <effect> [actor]")
        .Cheat();

constinit cvar::ConsoleCommand SetAttributeCommand =
    cvar::Command<&RunSetAttribute>("game.abilities.set_attribute")
        .Help("Change the base value of an attribute: "
              "game.abilities.set_attribute <attribute> <value> [actor]")
        .Cheat();

const cvar::ConsoleCommand* const ConsoleCommands[] = {
    &ListAbilitiesCommand, &DumpAbilitiesCommand,   &WhyAbilityCommand,
    &GiveAbilityCommand,   &ActivateAbilityCommand, &CancelAbilityCommand,
    &ApplyEffectCommand,   &RemoveEffectCommand,    &SetAttributeCommand,
};

constinit CVar<bool> IgnoreCostVar = cvar::Var("game.abilities.ignore_cost", false)
                                         .Help("Start abilities without checking or paying costs")
                                         .Cheat();

constinit CVar<bool> IgnoreCooldownVar =
    cvar::Var("game.abilities.ignore_cooldown", false)
        .Help("Start abilities without checking or starting cooldowns")
        .Cheat();

} // namespace

Result<void> RegisterAbilityCommands(config::ConfigContext& context) noexcept {
    return context.Register(ListAbilitiesCommand, DumpAbilitiesCommand, WhyAbilityCommand,
                            GiveAbilityCommand, ActivateAbilityCommand, CancelAbilityCommand,
                            ApplyEffectCommand, RemoveEffectCommand, SetAttributeCommand,
                            IgnoreCostVar, IgnoreCooldownVar);
}

Result<void> BindAbilityCommands(config::ConfigContext& context, AbilityConsole& console) noexcept {
    for (const cvar::ConsoleCommand* const command : ConsoleCommands) {
        if (auto bound = context.BindCommand(*command, console); !bound) {
            return bound;
        }
    }

    return Result<void>::Success();
}

void UnbindAbilityCommands(config::ConfigContext& context, AbilityConsole& console) noexcept {
    for (const cvar::ConsoleCommand* const command : ConsoleCommands) {
        // 묶지 못한 명령이면 그대로 지나간다.
        (void)context.UnbindCommand(*command, console);
    }
}

bool IgnoresAbilityCost() noexcept {
    return IgnoreCostVar.GetOrDefault();
}

bool IgnoresAbilityCooldown() noexcept {
    return IgnoreCooldownVar.GetOrDefault();
}

} // namespace rocks::detail
