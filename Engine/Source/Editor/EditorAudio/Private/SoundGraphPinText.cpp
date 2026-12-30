#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphPinText.h"

#include <Audio/Decibels.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ArrayTypeText = Loc("SoundGraphEditor.PinType.Array", "{Element} Array");
constexpr TextLiteral SecondsText = Loc("SoundGraphEditor.PinValue.Seconds", "{Seconds} s");
constexpr TextLiteral DecibelsText = Loc("SoundGraphEditor.PinValue.Decibels", "{Decibels} dB");
constexpr TextLiteral SilentText = Loc("SoundGraphEditor.PinValue.Silent", "Silent");
constexpr TextLiteral TriggersText =
    Loc("SoundGraphEditor.PinValue.Triggers",
        "{Count, plural, one {Triggered # time} other {Triggered # times}}");
constexpr TextLiteral ItemsText =
    Loc("SoundGraphEditor.PinValue.Items", "{Count, plural, one {# item} other {# items}}");
constexpr TextLiteral TrueText = Loc("SoundGraphEditor.PinValue.True", "True");
constexpr TextLiteral FalseText = Loc("SoundGraphEditor.PinValue.False", "False");
constexpr TextLiteral NoneText = Loc("SoundGraphEditor.PinValue.None", "None");

// 숫자 하나의 글자가 모두 들어가는 크기다(double의 고정 소수 표기가 가장 길다).
constexpr usize NumberBytes = 352;

Text FixedNumber(double value, bool fourDecimals) noexcept {
    char bytes[NumberBytes];
    FixedStringBuilder text{Span<char>(bytes)};
    const Result<void> written = fourDecimals ? text.TryAppendFormat("{:.4f}", value)
                                              : text.TryAppendFormat("{:.1f}", value);
    return written ? Text::FromValue(text.View()) : Text(Invariant("?"));
}

Text AudioText(double peak) noexcept {
    const float decibels = audio::LinearToDecibels(
        static_cast<float>(peak), audio::DecibelsToLinear(SoundPinSilenceDecibels - 1.0f));
    return decibels < SoundPinSilenceDecibels
               ? Text(SilentText)
               : Text::Format(DecibelsText, {{"Decibels", FixedNumber(decibels, false)}});
}

Text QuotedText(const soundgraph::SoundGraphProbeReading& reading) noexcept {
    char bytes[soundgraph::SoundGraphProbeTextBytes + 2];
    FixedStringBuilder text{Span<char>(bytes)};
    const StringView value(reading.text, reading.textBytes);
    return text.TryAppendFormat("\"{}\"", value) ? Text::FromValue(text.View()) : Text();
}

Text ElementTypeText(soundgraph::SoundPinType type) noexcept {
    using Pin = soundgraph::SoundPinType;
    switch (type) {
    case Pin::Audio:
        return Text(Loc("SoundGraphEditor.PinType.Audio", "Audio"));
    case Pin::Trigger:
        return Text(Loc("SoundGraphEditor.PinType.Trigger", "Trigger"));
    case Pin::Float:
        return Text(Loc("SoundGraphEditor.PinType.Float", "Float"));
    case Pin::Int:
        return Text(Loc("SoundGraphEditor.PinType.Int", "Int"));
    case Pin::Bool:
        return Text(Loc("SoundGraphEditor.PinType.Bool", "Bool"));
    case Pin::Time:
        return Text(Loc("SoundGraphEditor.PinType.Time", "Time"));
    case Pin::Clip:
        return Text(Loc("SoundGraphEditor.PinType.Clip", "Clip"));
    case Pin::String:
        return Text(Loc("SoundGraphEditor.PinType.String", "String"));
    case Pin::WaveTable:
        return Text(Loc("SoundGraphEditor.PinType.WaveTable", "WaveTable"));
    case Pin::WaveTableBank:
        return Text(Loc("SoundGraphEditor.PinType.WaveTableBank", "WaveTable Bank"));
    default:
        return Text();
    }
}

} // namespace

Text SoundPinTypeText(soundgraph::SoundPinType type) noexcept {
    Text element = ElementTypeText(soundgraph::SoundArrayElementType(type));
    if (!soundgraph::IsSoundArrayType(type) || element.IsEmpty()) {
        return element;
    }

    return Text::Format(ArrayTypeText, {{"Element", element}});
}

Text SoundPinValueText(const soundgraph::SoundGraphProbeReading& reading,
                       const Text& assetName) noexcept {
    using Pin = soundgraph::SoundPinType;
    if (!reading.hasValue) {
        return Text();
    }

    if (soundgraph::IsSoundArrayType(reading.type)) {
        return Text::Format(ItemsText, {{"Count", reading.integer}});
    }

    switch (reading.type) {
    case Pin::Audio:
        return AudioText(reading.number);
    case Pin::Trigger:
        return Text::Format(TriggersText, {{"Count", reading.triggers}});
    case Pin::Float:
        return FixedNumber(reading.number, true);
    case Pin::Int:
        return Text::Integer(reading.integer);
    case Pin::Bool:
        return Text(reading.integer != 0 ? TrueText : FalseText);
    case Pin::Time:
        return Text::Format(SecondsText, {{"Seconds", FixedNumber(reading.number, true)}});
    case Pin::String:
        return QuotedText(reading);
    case Pin::Clip:
    case Pin::WaveTableBank:
        return assetName.IsEmpty() ? Text(NoneText) : assetName.Clone();
    default:
        return Text();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
