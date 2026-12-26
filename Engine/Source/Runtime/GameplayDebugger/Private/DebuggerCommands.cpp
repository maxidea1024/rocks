#include "DebuggerCommands.h"

#include "DebuggerConsole.h"

#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::detail {

namespace {

// 묶인 콘솔에 run(console, text)를 시키고 그 글을 쓴다.
template <class Run>
Result<void> RunOnDebugger(cvar::CommandContext& context, const Run& run) noexcept {
    auto* const console = context.Target<DebuggerConsole>();
    if (console == nullptr) {
        return context.Write("no game is running\n");
    }

    StringBuilder<> text(context.GetAllocator());
    run(*console, static_cast<StringBuilderBase&>(text));
    auto written = text.Status();
    return written ? context.Write(text.View()) : Move(written);
}

Result<void> RunToggleDebugger(cvar::CommandContext& context) noexcept {
    return RunOnDebugger(context, [](DebuggerConsole& console, StringBuilderBase& out) noexcept {
        console.Toggle(out);
    });
}

Result<void> RunSelectTarget(cvar::CommandContext& context, StringView actor) noexcept {
    return RunOnDebugger(context, [&](DebuggerConsole& console, StringBuilderBase& out) noexcept {
        console.Select(actor, out);
    });
}

Result<void> RunSelectPlayer(cvar::CommandContext& context) noexcept {
    return RunOnDebugger(context, [](DebuggerConsole& console, StringBuilderBase& out) noexcept {
        console.SelectPlayer(out);
    });
}

Result<void> RunSetCategory(cvar::CommandContext& context, StringView category,
                            StringView state) noexcept {
    return RunOnDebugger(context, [&](DebuggerConsole& console, StringBuilderBase& out) noexcept {
        console.SetCategory(category, state, out);
    });
}

Result<void> RunListCategories(cvar::CommandContext& context) noexcept {
    return RunOnDebugger(context, [](DebuggerConsole& console, StringBuilderBase& out) noexcept {
        console.List(out);
    });
}

Result<void> RunSetCamera(cvar::CommandContext& context, StringView state) noexcept {
    return RunOnDebugger(context, [&](DebuggerConsole& console, StringBuilderBase& out) noexcept {
        console.SetCamera(state, out);
    });
}

Result<void> RunSetGameUi(cvar::CommandContext& context, StringView state) noexcept {
    return RunOnDebugger(context, [&](DebuggerConsole& console, StringBuilderBase& out) noexcept {
        console.SetGameUi(state, out);
    });
}

constinit cvar::ConsoleCommand ToggleDebuggerCommand =
    cvar::Command<&RunToggleDebugger>("game.debugger.toggle")
        .Help("Open or close the gameplay debugger of the first local player")
        .Cheat();

constinit cvar::ConsoleCommand SelectTargetCommand =
    cvar::Command<&RunSelectTarget>("game.debugger.select")
        .Help("Show an actor in the gameplay debugger: game.debugger.select [actor]. The actor is "
              "Hero#12, #12 or Hero; without it the pawn in view is used")
        .Cheat();

constinit cvar::ConsoleCommand SelectPlayerCommand =
    cvar::Command<&RunSelectPlayer>("game.debugger.select_player")
        .Help("Show the pawn of the first local player in the gameplay debugger")
        .Cheat();

constinit cvar::ConsoleCommand SetCategoryCommand =
    cvar::Command<&RunSetCategory>("game.debugger.category")
        .Help("Turn a category of the gameplay debugger on or off: "
              "game.debugger.category <name> [on|off]. Without a state it is toggled")
        .Cheat();

constinit cvar::ConsoleCommand ListCategoriesCommand =
    cvar::Command<&RunListCategories>("game.debugger.list")
        .Help("Print the categories of the gameplay debugger with their keys")
        .Cheat();

constinit cvar::ConsoleCommand SetCameraCommand =
    cvar::Command<&RunSetCamera>("game.debugger.camera")
        .Help("Fly around with a free camera while the gameplay debugger is on: "
              "game.debugger.camera [on|off]. Without a state it is toggled")
        .Cheat();

constinit cvar::ConsoleCommand SetGameUiCommand =
    cvar::Command<&RunSetGameUi>("game.debugger.ui")
        .Help("Show or hide the game UI while the gameplay debugger is on: "
              "game.debugger.ui [on|off]. Without a state it is toggled")
        .Cheat();

const cvar::ConsoleCommand* const DebuggerCommandList[] = {
    &ToggleDebuggerCommand, &SelectTargetCommand, &SelectPlayerCommand, &SetCategoryCommand,
    &ListCategoriesCommand, &SetCameraCommand,    &SetGameUiCommand,
};

} // namespace

Result<void> RegisterDebuggerCommands(config::ConfigContext& context) noexcept {
    return context.Register(ToggleDebuggerCommand, SelectTargetCommand, SelectPlayerCommand,
                            SetCategoryCommand, ListCategoriesCommand, SetCameraCommand,
                            SetGameUiCommand);
}

Result<void> BindDebuggerCommands(config::ConfigContext& context,
                                  DebuggerConsole& console) noexcept {
    for (const cvar::ConsoleCommand* const command : DebuggerCommandList) {
        if (auto bound = context.BindCommand(*command, console); !bound) {
            return bound;
        }
    }

    return Result<void>::Success();
}

void UnbindDebuggerCommands(config::ConfigContext& context, DebuggerConsole& console) noexcept {
    for (const cvar::ConsoleCommand* const command : DebuggerCommandList) {
        // 묶지 못한 명령이면 그대로 지나간다.
        (void)context.UnbindCommand(*command, console);
    }
}

} // namespace rocks::detail
