#pragma once

#include <Core/Text/StringView.h>
#include <SoundGraph/SoundGraphTypes.h>

namespace rocks::editor {

// type 값이 쓰는 속성 필드의 도구 이름이다(SoundConstantProperties, SoundGraphInputProperties,
// SoundVariableProperties, SoundArrayElementValue가 같은 이름을 쓴다). 배열과 WaveTable은 원소
// 목록이다. 값이 없는 타입(Audio, Trigger)이면 빈 글이다.
//
// 사용 예:
//   const StringView field = SoundValueField(type.valueType);
//   if (!field.IsEmpty()) { ... "properties." + field ... }
inline constexpr StringView SoundValueField(soundgraph::SoundPinType type) noexcept {
    using Pin = soundgraph::SoundPinType;
    switch (type) {
    case Pin::Float:
        return "floatValue";
    case Pin::Int:
        return "intValue";
    case Pin::Bool:
        return "boolValue";
    case Pin::Time:
        return "timeValue";
    case Pin::Clip:
        return "clipAsset";
    case Pin::WaveTableBank:
        return "waveTableBankAsset";
    case Pin::String:
        return "stringValue";
    case Pin::FloatArray:
    case Pin::IntArray:
    case Pin::BoolArray:
    case Pin::ClipArray:
    case Pin::StringArray:
    case Pin::TimeArray:
    case Pin::WaveTableBankArray:
    case Pin::WaveTable:
        return "arrayValue";
    case Pin::Audio:
    case Pin::Trigger:
        break;
    }

    return {};
}

// 값 목록(arrayValue)의 원소 타입이다. WaveTable의 원소는 실수 표본이다.
inline constexpr soundgraph::SoundPinType
SoundValueElementType(soundgraph::SoundPinType type) noexcept {
    return type == soundgraph::SoundPinType::WaveTable ? soundgraph::SoundPinType::Float
                                                       : soundgraph::SoundArrayElementType(type);
}

} // namespace rocks::editor
