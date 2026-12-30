#include "AnimationNodeNames.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraphTools/AnimationParameterText.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <Localization/Text.h>

namespace rocks {

namespace animation_parameter_text {

constexpr StringView FormatKey = "format";
constexpr StringView FormatName = "Rocks.AnimationParameter";
constexpr StringView VersionKey = "version";
constexpr int64 FormatVersion = 1;
constexpr StringView ParameterNameKey = "name";
constexpr StringView TypeKey = "type";
constexpr StringView ValueKey = "value";
constexpr StringView TooltipKey = "tooltip";

// 클립보드에는 다른 프로그램의 큰 글이 있을 수 있다.
constexpr uint64 MaxTextBytes = uint64{1} << 20;

// 글에 적는 타입의 이름이다. AnimationValueType의 차례다.
constexpr StringView TypeNames[AnimationValueTypeCount] = {"Bool", "Int",  "Float",
                                                           "Vec2", "Vec3", "Name"};

constexpr uint32 MaxComponents = 3;

// 수를 배열로 적는 타입의 성분 수다. 아니면 0이다.
constexpr uint32 VectorSize(AnimationValueType type) noexcept {
    switch (type) {
    case AnimationValueType::Vec2:
        return 2;
    case AnimationValueType::Vec3:
        return 3;
    default:
        return 0;
    }
}

Result<void> WriteName(Name name, NamePool& names, JsonWriter& writer) noexcept {
    if (name.IsNone()) {
        return writer.String(StringView());
    }

    auto text = names.Acquire(name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    // 읽을 때 받지 않는 길이다.
    if (text.Value().View().ByteCount() > AnimationMaxNameBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return writer.String(text.Value().View());
}

Result<void> WriteValue(const AnimationGraphParameter& parameter, NamePool& names,
                        JsonWriter& writer) noexcept {
    const AnimationGraphValue& value = parameter.defaultValue;
    switch (parameter.type) {
    case AnimationValueType::Bool:
        return writer.Bool(value.boolValue);
    case AnimationValueType::Int:
        return writer.Int64(value.intValue);
    case AnimationValueType::Float:
        return writer.Float(value.x);
    case AnimationValueType::Name:
        return WriteName(value.name, names, writer);
    case AnimationValueType::Vec2:
    case AnimationValueType::Vec3:
        break;
    }

    if (auto begun = writer.BeginArray(); !begun) {
        return begun;
    }

    const float components[MaxComponents] = {value.x, value.y, value.z};
    for (uint32 index = 0; index < VectorSize(parameter.type); ++index) {
        if (auto written = writer.Float(components[index]); !written) {
            return written;
        }
    }

    return writer.EndArray();
}

Result<void> WriteText(StringView key, StringView value, JsonWriter& writer) noexcept {
    auto written = writer.Key(key);
    return written ? writer.String(value) : Move(written);
}

template <typename T>
Result<T> Corrupt() noexcept {
    return Result<T>::Failure(ErrorCode::CorruptData);
}

// 유한한 수만 받는다.
Result<void> ReadNumber(JsonValue value, float& out) noexcept {
    if (!value.IsNumber()) {
        return Corrupt<void>();
    }

    auto number = TryParseFloat(value.RawNumber());
    if (!number) {
        return Corrupt<void>();
    }

    out = number.Value();
    return Result<void>::Success();
}

// 빈 글은 None이다.
Result<Name> ReadName(JsonValue value, NamePool& names) noexcept {
    if (!value.IsString() || value.GetString().ByteCount() > AnimationMaxNameBytes) {
        return Corrupt<Name>();
    }

    return names.TryIntern(value.GetString());
}

Result<void> ReadValue(AnimationValueType type, JsonValue value, NamePool& names,
                       AnimationGraphValue& out) noexcept {
    switch (type) {
    case AnimationValueType::Bool:
        if (!value.IsBool()) {
            return Corrupt<void>();
        }

        out.boolValue = value.GetBool();
        return Result<void>::Success();
    case AnimationValueType::Int: {
        auto number = value.IsNumber() ? value.TryGetInt64() : Corrupt<int64>();
        const int32 narrowed = number ? static_cast<int32>(number.Value()) : 0;
        if (!number || narrowed != number.Value()) {
            return Corrupt<void>();
        }

        out.intValue = narrowed;
        return Result<void>::Success();
    }
    case AnimationValueType::Float:
        return ReadNumber(value, out.x);
    case AnimationValueType::Name: {
        auto name = ReadName(value, names);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        out.name = name.Value();
        return Result<void>::Success();
    }
    case AnimationValueType::Vec2:
    case AnimationValueType::Vec3:
        break;
    }

    const uint32 count = VectorSize(type);
    if (!value.IsArray() || value.Size() != count) {
        return Corrupt<void>();
    }

    float* const components[MaxComponents] = {&out.x, &out.y, &out.z};
    for (uint32 index = 0; index < count; ++index) {
        if (auto read = ReadNumber(value.At(index), *components[index]); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

// 파라미터의 글이면 참이고 document에 내용이 있다. 오류: 할당 실패.
Result<bool> Open(StringView text, JsonDocument& document) noexcept {
    JsonReadOptions options;
    options.maxInputBytes = MaxTextBytes;
    const JsonError error = document.Parse(text, options);
    if (error.code == JsonErrorCode::OutOfMemory) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    const JsonValue format = error.Succeeded() ? document.Root().Find(FormatKey) : JsonValue();
    return Result<bool>::Success(format.IsString() && format.GetString() == FormatName);
}

} // namespace animation_parameter_text

Result<void> WriteAnimationParameterText(const AnimationGraphParameter& parameter, NamePool& names,
                                         StringBuilderBase& out) noexcept {
    using namespace animation_parameter_text;
    const uint32 type = static_cast<uint32>(parameter.type);
    if (type >= AnimationValueTypeCount || parameter.name.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 붙일 수 없는 글을 만들지 않는다.
    auto name = names.Acquire(parameter.name);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (!CheckAnimationNameText(name.Value().View(), true).IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize start = out.ByteCount();
    JsonWriter writer(out, JsonWriterOptions{.compact = true});
    if (auto begun = writer.BeginObject(); !begun) {
        return begun;
    }

    if (auto written = WriteText(FormatKey, FormatName, writer); !written) {
        return written;
    }

    if (auto key = writer.Key(VersionKey); !key) {
        return key;
    }

    if (auto written = writer.Int64(FormatVersion); !written) {
        return written;
    }

    if (auto written = WriteText(ParameterNameKey, name.Value().View(), writer); !written) {
        return written;
    }

    if (auto written = WriteText(TypeKey, TypeNames[type], writer); !written) {
        return written;
    }

    if (auto key = writer.Key(ValueKey); !key) {
        return key;
    }

    if (auto written = WriteValue(parameter, names, writer); !written) {
        return written;
    }

    if (auto written = WriteText(TooltipKey, parameter.tooltip.SourcePattern(), writer); !written) {
        return written;
    }

    if (auto ended = writer.EndObject(); !ended) {
        return ended;
    }

    if (auto finished = writer.Finish(); !finished) {
        return finished;
    }

    return out.ByteCount() - start <= MaxTextBytes
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::CapacityExceeded);
}

bool IsAnimationParameterText(StringView text, Allocator& allocator) noexcept {
    JsonDocument document(allocator);
    const auto opened = animation_parameter_text::Open(text, document);
    return opened && opened.Value();
}

Result<AnimationGraphParameter> ReadAnimationParameterText(StringView text, NamePool& names,
                                                           Allocator& allocator) noexcept {
    using namespace animation_parameter_text;
    using Read = Result<AnimationGraphParameter>;
    JsonDocument document(allocator);
    const auto opened = Open(text, document);
    if (!opened) {
        return Read::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Read::Failure(ErrorCode::InvalidArgument);
    }

    const JsonValue root = document.Root();
    const JsonValue version = root.Find(VersionKey);
    const auto number = version.IsNumber() ? version.TryGetInt64() : Corrupt<int64>();
    if (!number || number.Value() < FormatVersion) {
        return Corrupt<AnimationGraphParameter>();
    }

    if (number.Value() > FormatVersion) {
        return Read::Failure(ErrorCode::Unsupported);
    }

    const JsonValue name = root.Find(ParameterNameKey);
    const JsonValue type = root.Find(TypeKey);
    const JsonValue value = root.Find(ValueKey);
    const JsonValue tooltip = root.Find(TooltipKey);
    if (!name.IsString() || !CheckAnimationNameText(name.GetString(), true).IsValid() ||
        !type.IsString() || !value.IsValid() || !tooltip.IsString()) {
        return Corrupt<AnimationGraphParameter>();
    }

    AnimationGraphParameter parameter;
    uint32 found = 0;
    while (found < AnimationValueTypeCount && TypeNames[found] != type.GetString()) {
        ++found;
    }

    if (found == AnimationValueTypeCount) {
        return Corrupt<AnimationGraphParameter>();
    }

    parameter.type = static_cast<AnimationValueType>(found);
    auto interned = names.TryIntern(name.GetString());
    if (!interned) {
        return Read::Failure(interned.Error());
    }

    parameter.name = interned.Value();
    if (auto read = ReadValue(parameter.type, value, names, parameter.defaultValue); !read) {
        return Read::Failure(read.Error());
    }

    if (!tooltip.GetString().IsEmpty()) {
        parameter.tooltip = Text::FromValue(tooltip.GetString());
    }

    return Read::Success(Move(parameter));
}

} // namespace rocks
