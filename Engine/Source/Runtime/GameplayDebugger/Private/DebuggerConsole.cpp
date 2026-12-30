#include "DebuggerConsole.h"

#include "DebuggerKeys.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <GameplayDebugger/GameplayDebuggerSubsystem.h>
#include <InputActions/InputKey.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 명령은 첫 로컬 플레이어의 것이다.
constexpr uint32 ConsolePlayer = 0;

void AppendFailure(ErrorCode error, StringBuilderBase& out) noexcept {
    if (error == ErrorCode::NotFound) {
        out.Append("there is no local player\n");
    } else {
        out.AppendFormat("the gameplay debugger is not available ({})\n", ErrorCodeName(error));
    }
}

void AppendKeys(const GameplayDebuggerCategoryState& category, StringBuilderBase& out) noexcept {
    for (const GameplayDebuggerKey& key : category.keys) {
        out.AppendFormat("      [{}{}{}{}] {}\n", key.control ? StringView("Ctrl+") : StringView(),
                         key.alt ? StringView("Alt+") : StringView(),
                         key.shift ? StringView("Shift+") : StringView(),
                         input::InputKeyName(input::InputKey::FromKey(key.key)), key.help);
    }
}

// "on"이나 "off"가 정하는 상태다. 비었으면 current의 반대다. 모르는 말이면 out에 알리고 비었다.
Optional<bool> ParseSwitch(StringView state, bool current, StringBuilderBase& out) noexcept {
    const StringView text = state.TrimAscii();
    if (text.IsEmpty()) {
        return !current;
    }

    const bool turnsOn = EqualsIgnoringAsciiCase(text, "on");
    if (!turnsOn && !EqualsIgnoringAsciiCase(text, "off")) {
        out.AppendFormat("\"{}\" is not a state; write on or off\n", text);
        return {};
    }

    return turnsOn;
}

} // namespace

void DebuggerConsole::Open(World& world) noexcept {
    world_ = &world;
}

void DebuggerConsole::Close(const World& world) noexcept {
    if (world_ == &world) {
        world_ = nullptr;
    }
}

GameplayDebuggerSubsystem* DebuggerConsole::FindDebugger(StringBuilderBase& out) noexcept {
    if (world_ == nullptr) {
        out.Append("no world is open\n");
        return nullptr;
    }

    auto* const debugger = world_->GetSubsystem<GameplayDebuggerSubsystem>();
    if (debugger == nullptr) {
        out.Append("this world has no gameplay debugger\n");
    }

    return debugger;
}

GameplayDebuggerSubsystem* DebuggerConsole::FindOpenDebugger(StringBuilderBase& out) noexcept {
    auto* const debugger = FindDebugger(out);
    if (debugger != nullptr && !debugger->IsActive(ConsolePlayer)) {
        out.Append("the gameplay debugger is off\n");
        return nullptr;
    }

    return debugger;
}

void DebuggerConsole::Toggle(StringBuilderBase& out) noexcept {
    auto* const debugger = FindDebugger(out);
    if (debugger == nullptr) {
        return;
    }

    const bool isActive = !debugger->IsActive(ConsolePlayer);
    if (auto changed = debugger->SetActive(ConsolePlayer, isActive); !changed) {
        AppendFailure(changed.Error(), out);
        return;
    }

    out.Append(isActive ? "the gameplay debugger is on\n" : "the gameplay debugger is off\n");
}

void DebuggerConsole::Select(StringView actor, StringBuilderBase& out) noexcept {
    auto* const debugger = FindDebugger(out);
    if (debugger == nullptr) {
        return;
    }

    const StringView text = actor.TrimAscii();
    if (text.IsEmpty()) {
        const auto selected = debugger->SelectViewedPawn(ConsolePlayer);
        if (!selected) {
            AppendFailure(selected.Error(), out);
            return;
        }

        ShowTarget(*debugger, selected.Value(), out);
        return;
    }

    const Optional<ActorName> name = ActorName::Parse(text);
    if (!name.HasValue()) {
        out.AppendFormat("\"{}\" is not the name of an Actor; write Hero#12, #12 or Hero\n", text);
        return;
    }

    Array<ObjectHandle> found(out.GetAllocator());
    if (auto listed = FindNamedActors(*world_, name.Value(), found); !listed) {
        out.AppendFormat("can't look for the Actor ({})\n", ErrorCodeName(listed.Error()));
        return;
    }

    if (found.IsEmpty()) {
        out.AppendFormat("there is no Actor \"{}\"\n", text);
        return;
    }

    if (found.Size() > 1) {
        AppendActorChoices(*world_, text, found.View(), out);
        return;
    }

    if (auto changed = debugger->SetTarget(ConsolePlayer, found[0]); !changed) {
        AppendFailure(changed.Error(), out);
        return;
    }

    ShowTarget(*debugger, found[0], out);
}

void DebuggerConsole::SelectPlayer(StringBuilderBase& out) noexcept {
    auto* const debugger = FindDebugger(out);
    if (debugger == nullptr) {
        return;
    }

    const auto selected = debugger->SelectOwnPawn(ConsolePlayer);
    if (!selected) {
        AppendFailure(selected.Error(), out);
        return;
    }

    ShowTarget(*debugger, selected.Value(), out);
}

void DebuggerConsole::ShowTarget(GameplayDebuggerSubsystem& debugger, ObjectHandle target,
                                 StringBuilderBase& out) noexcept {
    if (target.IsNull()) {
        out.Append("there is no pawn in view\n");
        return;
    }

    if (auto opened = debugger.SetActive(ConsolePlayer, true); !opened) {
        AppendFailure(opened.Error(), out);
        return;
    }

    // 켤 때 대상을 새로 고르므로 그 뒤에 정한다.
    if (auto changed = debugger.SetTarget(ConsolePlayer, target); !changed) {
        AppendFailure(changed.Error(), out);
        return;
    }

    out.Append("the gameplay debugger shows ");
    AppendObjectName(*world_, target, out);
    out.Append("\n");
}

void DebuggerConsole::SetCategory(StringView category, StringView state,
                                  StringBuilderBase& out) noexcept {
    auto* const debugger = FindDebugger(out);
    if (debugger == nullptr) {
        return;
    }

    Array<GameplayDebuggerCategoryState> categories(out.GetAllocator());
    if (auto listed = debugger->Categories(ConsolePlayer, categories); !listed) {
        AppendFailure(listed.Error(), out);
        return;
    }

    const GameplayDebuggerCategoryState* found = nullptr;
    for (const GameplayDebuggerCategoryState& candidate : categories) {
        if (EqualsIgnoringAsciiCase(candidate.name, category)) {
            found = &candidate;
        }
    }

    if (found == nullptr) {
        out.AppendFormat("there is no category \"{}\" (game.debugger.list prints them)\n",
                         category);
        return;
    }

    const Optional<bool> isEnabled = ParseSwitch(state, found->isEnabled, out);
    if (!isEnabled.HasValue()) {
        return;
    }

    if (auto changed = debugger->SetCategoryEnabled(ConsolePlayer, found->name, isEnabled.Value());
        !changed) {
        AppendFailure(changed.Error(), out);
        return;
    }

    out.AppendFormat("{} is {}\n", found->name,
                     isEnabled.Value() ? StringView("on") : StringView("off"));
}

void DebuggerConsole::SetCamera(StringView state, StringBuilderBase& out) noexcept {
    auto* const debugger = FindOpenDebugger(out);
    if (debugger == nullptr) {
        return;
    }

    const Optional<bool> isOn = ParseSwitch(state, debugger->IsCameraEnabled(ConsolePlayer), out);
    if (!isOn.HasValue()) {
        return;
    }

    if (auto changed = debugger->SetCameraEnabled(ConsolePlayer, isOn.Value()); !changed) {
        if (changed.Error() == ErrorCode::NotReady) {
            out.Append("there is no game camera yet\n");
        } else {
            AppendFailure(changed.Error(), out);
        }

        return;
    }

    out.Append(isOn.Value() ? "the free camera is on\n" : "the free camera is off\n");
}

void DebuggerConsole::SetGameUi(StringView state, StringBuilderBase& out) noexcept {
    auto* const debugger = FindOpenDebugger(out);
    if (debugger == nullptr) {
        return;
    }

    const Optional<bool> isShown =
        ParseSwitch(state, !debugger->IsGameUiHidden(ConsolePlayer), out);
    if (!isShown.HasValue()) {
        return;
    }

    if (auto changed = debugger->SetGameUiHidden(ConsolePlayer, !isShown.Value()); !changed) {
        AppendFailure(changed.Error(), out);
        return;
    }

    out.Append(isShown.Value() ? "the game UI is on\n" : "the game UI is off\n");
}

void DebuggerConsole::List(StringBuilderBase& out) noexcept {
    auto* const debugger = FindDebugger(out);
    if (debugger == nullptr) {
        return;
    }

    Array<GameplayDebuggerCategoryState> categories(out.GetAllocator());
    if (auto listed = debugger->Categories(ConsolePlayer, categories); !listed) {
        AppendFailure(listed.Error(), out);
        return;
    }

    if (categories.IsEmpty()) {
        out.Append("no loaded module offers a category\n");
        return;
    }

    for (const GameplayDebuggerCategoryState& category : categories) {
        out.AppendFormat("  row {}, key {}: {} ({})\n",
                         static_cast<uint64>(category.slot / DebuggerSlotsPerRow),
                         static_cast<uint64>(category.slot % DebuggerSlotsPerRow), category.name,
                         category.isEnabled ? StringView("on") : StringView("off"));
        AppendKeys(category, out);
    }
}

} // namespace rocks::detail
