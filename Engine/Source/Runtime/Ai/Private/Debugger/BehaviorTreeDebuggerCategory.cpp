#include "BehaviorTreeDebuggerCategory.h"

#include "DebuggerObjects.h"

#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr float BlackboardColumn = 600.0f;
constexpr usize ScrollLines = 5;

// BehaviorTreeDebuggerCategory::Keys의 차례다.
constexpr usize ScrollUpKey = 0;
constexpr usize ScrollDownKey = 1;

// text에서 줄 하나를 떼어 낸다.
StringView TakeLine(StringView& text) noexcept {
    StringView line;
    StringView rest;
    if (!text.Split("\n", line, rest, StringComparison::CaseSensitive)) {
        line = text;
    }

    text = rest;
    return line;
}

usize CountLines(StringView text) noexcept {
    usize count = 0;
    while (!text.IsEmpty()) {
        (void)TakeLine(text);
        ++count;
    }

    return count;
}

} // namespace

BehaviorTreeDebuggerCategory::BehaviorTreeDebuggerCategory(Allocator& allocator) noexcept
    : text_(allocator) {
}

Span<const GameplayDebuggerKey> BehaviorTreeDebuggerCategory::Keys() noexcept {
    static constexpr GameplayDebuggerKey keys[] = {
        {.key = input::Key::PageUp, .shift = true, .help = "Scroll the blackboard up"},
        {.key = input::Key::PageDown, .shift = true, .help = "Scroll the blackboard down"}};
    return Span<const GameplayDebuggerKey>(keys);
}

void BehaviorTreeDebuggerCategory::Collect(const GameplayDebuggerContext& context,
                                           GameplayDebuggerReport& out) noexcept {
    World& world = context.world;
    ObjectHandle brain;
    ObjectHandle blackboard;
    (void)world.With<AiController>(AiControllerOf(world, context.target),
                                   [&](AiController& value) noexcept {
                                       brain = value.Brain();
                                       blackboard = value.Blackboard();
                                   });
    if (brain.IsNull()) {
        // 문이나 상자처럼 Controller 없이 판단하는 Actor다.
        brain = world.FindComponent<BrainComponent>(context.target);
    }

    if (brain.IsNull()) {
        out.Line().Text("Brain: ").Value("none");
        return;
    }

    out.BeginColumns(0.0f);
    GameplayDebuggerLine brainLine = out.Line();
    brainLine.Text("Brain: ");
    AddObjectName(world, brain, brainLine);
    // 메모리가 모자라면 글의 뒤만 빠진다.
    text_.Clear();
    (void)world.With<BrainComponent>(
        brain, [&](BrainComponent& value) noexcept { (void)value.DescribeLogic(text_); });
    StringView logic = text_.View();
    while (!logic.IsEmpty()) {
        out.Line().Text(TakeLine(logic));
    }

    text_.Clear();
    (void)world.With<BlackboardComponent>(blackboard, [&](BlackboardComponent& value) noexcept {
        (void)value.DebugInfoString(BlackboardDescription::KeyWithValue, text_);
    });
    if (!text_.IsEmpty()) {
        AddBlackboard(out);
    }

    out.EndColumns();
}

void BehaviorTreeDebuggerCategory::AddBlackboard(GameplayDebuggerReport& out) noexcept {
    out.BeginColumn(BlackboardColumn);
    out.Line()
        .Value("[Shift+PageUp]")
        .Text(" and ")
        .Value("[Shift+PageDown]")
        .Text(" scroll the blackboard");
    // 첫 줄은 에셋의 이름이라 늘 남는다.
    StringView text = text_.View();
    out.Line().Text(TakeLine(text));
    const usize keyCount = CountLines(text);
    scroll_ = math::Min(scroll_, keyCount > 0 ? keyCount - 1 : 0);
    for (usize index = 0; index < scroll_; ++index) {
        (void)TakeLine(text);
    }

    while (!text.IsEmpty()) {
        const StringView line = TakeLine(text);
        StringView key;
        StringView value;
        if (line.Split(":", key, value, StringComparison::CaseSensitive)) {
            out.Line().Text(key).Text(":").Value(value);
        } else {
            out.Line().Text(line);
        }
    }
}

void BehaviorTreeDebuggerCategory::OnKey(const GameplayDebuggerContext&, usize key) noexcept {
    if (key == ScrollUpKey) {
        scroll_ -= math::Min(scroll_, ScrollLines);
    } else if (key == ScrollDownKey) {
        // 끝을 넘으면 AddBlackboard가 자른다.
        scroll_ += ScrollLines;
    }
}

void BehaviorTreeDebuggerCategory::OnTargetChanged() noexcept {
    scroll_ = 0;
}

} // namespace rocks::detail
