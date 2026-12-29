#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputRuleText.h"

#include <Core/Move.h>
#include <InputActions/InputModifier.generated.h>
#include <InputActions/InputTrigger.generated.h>
#include <Localization/Loc.h>
#include <Meta/TypeSchema.h>
#include <Object/EditorDisplayText.h>

namespace rocks::editor {

namespace {

// 요약에 적는 규칙 수다. 나머지는 수만 적는다.
constexpr usize MaxListedRules = 8;

constexpr TextLiteral ListText = Loc("InputEditor.Rule.List", "{List}, {Item}");
constexpr TextLiteral MoreText = Loc("InputEditor.Rule.More", "{List}, and {Count} more");
constexpr TextLiteral SecondsText = Loc("InputEditor.Rule.Seconds", "{Name} ({Seconds} s)");
constexpr TextLiteral TapsText = Loc("InputEditor.Rule.Taps", "{Name} ({Count} taps, {Seconds} s)");

// value의 표시 이름이다. schema에 없는 값(손상된 데이터)은 번호다.
Result<Text> ValueName(const EnumSchema& schema, int64 value) noexcept {
    for (usize index = 0; index < schema.values.Size(); ++index) {
        if (schema.values[index].value == value) {
            return EnumeratorDisplayName(schema, index);
        }
    }

    return Result<Text>::Success(Text::Integer(value));
}

Result<Text> DescribeTrigger(const input::InputTrigger& trigger) noexcept {
    auto name = ValueName(GeneratedType<input::InputTriggerType>::Schema(),
                          static_cast<int64>(trigger.type));
    if (!name) {
        return name;
    }

    const auto withSeconds = [&name](float seconds) noexcept {
        return Result<Text>::Success(
            Text::Format(Text(SecondsText), {{"Name", name.Value()}, {"Seconds", seconds}}));
    };
    switch (trigger.type) {
    case input::InputTriggerType::Hold:
        return withSeconds(trigger.holdTime);
    case input::InputTriggerType::HoldAndRelease:
        return withSeconds(trigger.holdAndReleaseTime);
    case input::InputTriggerType::Tap:
        return withSeconds(trigger.tapReleaseTime);
    case input::InputTriggerType::Pulse:
        return withSeconds(trigger.pulseInterval);
    case input::InputTriggerType::RepeatedTap:
        return Result<Text>::Success(
            Text::Format(Text(TapsText), {{"Name", name.Value()},
                                          {"Count", trigger.tapCount},
                                          {"Seconds", trigger.tapReleaseTime}}));
    case input::InputTriggerType::Down:
    case input::InputTriggerType::Pressed:
    case input::InputTriggerType::Released:
    case input::InputTriggerType::ChordAction:
    case input::InputTriggerType::ChordBlocker:
        break;
    }

    return name;
}

Result<Text> DescribeModifier(const input::InputModifier& modifier) noexcept {
    return ValueName(GeneratedType<input::InputModifierKind>::Schema(),
                     static_cast<int64>(modifier.kind));
}

template <class Item, class Describe>
Result<Text> Join(Span<const Item> items, const Describe& describe) noexcept {
    // 한 겹씩 싸므로 글 풀기의 깊이 상한을 넘지 않게 앞의 것만 적는다. 한 줄에 다 보이지도 않는다.
    const usize shown = items.Size() < MaxListedRules ? items.Size() : MaxListedRules;
    Text list;
    for (usize index = 0; index < shown; ++index) {
        auto item = describe(items[index]);
        if (!item) {
            return item;
        }

        list = index == 0 ? Move(item.Value())
                          : Text::Format(Text(ListText), {{"List", list}, {"Item", item.Value()}});
    }

    return Result<Text>::Success(
        shown == items.Size()
            ? Move(list)
            : Text::Format(Text(MoreText), {{"List", list}, {"Count", items.Size() - shown}}));
}

} // namespace

Result<Text> SummarizeInputTriggers(Span<const input::InputTrigger> triggers) noexcept {
    return Join(triggers, DescribeTrigger);
}

Result<Text> SummarizeInputModifiers(Span<const input::InputModifier> modifiers) noexcept {
    return Join(modifiers, DescribeModifier);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
