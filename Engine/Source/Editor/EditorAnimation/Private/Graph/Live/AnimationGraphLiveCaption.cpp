#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveCaption.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/CultureRules.h>
#include <Localization/Loc.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_graph_live_caption {

constexpr TextLiteral LinesText = Invariant("{First}\n{Second}");
constexpr TextLiteral PercentText = Invariant("{Weight, number, percent}");
constexpr TextLiteral TopInputText = Invariant("{Input} {Share}");
constexpr TextLiteral ClipText =
    Loc("AnimationGraphEditor.Live.ClipTime", "{Position} / {Length}s",
        {.note = "The current time and the length of a playing clip, in seconds. Shown above a "
                 "node, so keep it short."});
constexpr TextLiteral BlendText =
    Loc("AnimationGraphEditor.Live.BlendPosition", "{Position} played",
        {.note = "How much of a blend space has played, as a percentage. Shown above a node, so "
                 "keep it short."});
constexpr TextLiteral ActiveText =
    Loc("AnimationGraphEditor.Live.ActiveTime", "Active for {Seconds}s",
        {.note = "How long a state of a state machine has been the current one, in seconds."});
constexpr TextLiteral LeaderText =
    Loc("AnimationGraphEditor.Live.SyncLeader", "{Group} (leader)",
        {.note = "The sync group of a playing clip that leads the group."});

// 이보다 큰 수는 자른다. 100년이 넘는 시간이다.
constexpr double LargestNumber = 1.0e12;

Text Percent(int64 percent) noexcept {
    return Text::Format(PercentText, {{"Weight", static_cast<double>(percent) / 100.0}});
}

// value는 10의 digits제곱분의 1 단위다.
Text Fixed(int64 value, uint8 digits, Allocator& allocator) noexcept {
    double scale = 1.0;
    for (uint8 digit = 0; digit < digits; ++digit) {
        scale *= 10.0;
    }

    TextNumber number = TextNumber::Real(static_cast<double>(value) / scale);
    number.minFractionDigits = digits;
    number.maxFractionDigits = digits;
    String shown(allocator);
    CultureRules::Root().FormatNumber(number, true, shown);
    return Text::FromValue(shown.View());
}

Text Lines(const Text& first, const Text& second) noexcept {
    return Text::Format(LinesText, {{"First", first}, {"Second", second}});
}

Text Active(int64 tenths, Allocator& allocator) noexcept {
    return Text::Format(ActiveText, {{"Seconds", Fixed(tenths, 1, allocator)}});
}

Text WithoutGroup(const AnimationGraphLiveCaption& caption, StringView inputName,
                  Allocator& allocator) noexcept {
    using Kind = AnimationGraphLiveCaption::Kind;
    switch (caption.kind) {
    case Kind::Clip:
        return Lines(Percent(caption.percent),
                     Text::Format(ClipText, {{"Position", Fixed(caption.time, 2, allocator)},
                                             {"Length", Fixed(caption.length, 2, allocator)}}));
    case Kind::Blend:
        return Lines(Percent(caption.percent),
                     Text::Format(BlendText, {{"Position", Percent(caption.time)}}));
    case Kind::TopInput:
        return Lines(Percent(caption.percent),
                     Text::Format(TopInputText, {{"Input", Text::FromValue(inputName)},
                                                 {"Share", Percent(caption.time)}}));
    case Kind::CurrentState:
        return Lines(Percent(caption.percent), Active(caption.time, allocator));
    case Kind::Junction:
        return Active(caption.time, allocator);
    default:
        return Percent(caption.percent);
    }
}

} // namespace animation_graph_live_caption

int64 RoundAnimationGraphLiveNumber(double value, double scale) noexcept {
    const double scaled = value * scale;
    // NaN도 여기서 걸린다.
    if (!(scaled > 0.0)) {
        return 0;
    }

    return math::RoundToInt64(math::Min(scaled, animation_graph_live_caption::LargestNumber));
}

Text MakeAnimationGraphLiveCaption(const AnimationGraphLiveCaption& caption, StringView inputName,
                                   StringView groupName, Allocator& allocator) noexcept {
    using namespace animation_graph_live_caption;
    Text text = WithoutGroup(caption, inputName, allocator);
    if (caption.group == 0) {
        return text;
    }

    Text group = Text::FromValue(groupName);
    return Lines(text,
                 caption.leadsSync ? Text::Format(LeaderText, {{"Group", group}}) : Move(group));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
