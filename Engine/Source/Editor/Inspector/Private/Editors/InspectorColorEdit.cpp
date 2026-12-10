#include "InspectorColorEdit.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

// 바이트 채널 최댓값이다.
constexpr double ColorByteMax = 255.0;

bool IsByteColor(ValueKind kind) noexcept {
    return kind == ValueKind::UInt8;
}

// 채널을 0–255 바이트로 자른다(쓰인 값은 이미 바이트다 — 형식 보증).
uint8 ChannelByte(double number) noexcept {
    return static_cast<uint8>(math::Clamp(number, 0.0, ColorByteMax));
}

} // namespace

ValueKind InspectorColorChannelKind(const FieldHandle& handle) noexcept {
    const FieldSchema* field = handle.Child(InspectorColorMembers[0]).Field();
    return field != nullptr ? field->value.kind : ValueKind::Opaque;
}

Result<InspectorShownColor> ReadInspectorColor(const FieldHandle& handle, ValueKind kind,
                                               Allocator& allocator) noexcept {
    double channels[InspectorColorChannelCount] = {};
    InspectorShownColor shown;
    for (uint32 index = 0; index < InspectorColorChannelCount; ++index) {
        FieldValue value(allocator);
        auto read = handle.Child(InspectorColorMembers[index]).Read(value);
        if (!read) {
            return Result<InspectorShownColor>::Failure(read.Error());
        }

        const Optional<double> number = FieldNumber(value);
        if (!number) {
            return Result<InspectorShownColor>::Failure(ErrorCode::TypeMismatch);
        }

        channels[index] = *number;
        shown.multiple = shown.multiple || read.Value() == InspectorValueState::Multiple;
    }

    if (IsByteColor(kind)) {
        shown.color =
            LinearColor::FromSRGB(Color(ChannelByte(channels[0]), ChannelByte(channels[1]),
                                        ChannelByte(channels[2]), ChannelByte(channels[3])));
    } else {
        shown.color = LinearColor(static_cast<float>(channels[0]), static_cast<float>(channels[1]),
                                  static_cast<float>(channels[2]), static_cast<float>(channels[3]));
    }

    return Result<InspectorShownColor>::Success(shown);
}

void InspectorColorEdit::Picked(LinearColor color) noexcept {
    pending = color;
}

void InspectorColorEdit::Cancelled() noexcept {
    pending.Reset();
}

void InspectorColorEdit::Closed() noexcept {
    if (!pending) {
        return;
    }

    const LinearColor color = *pending;
    pending.Reset();
    double channels[InspectorColorChannelCount] = {color.r, color.g, color.b, color.a};
    if (IsByteColor(kind)) {
        const Color encoded = color.ToSRGB();
        channels[0] = encoded.r;
        channels[1] = encoded.g;
        channels[2] = encoded.b;
        channels[3] = encoded.a;
    }

    FieldValue values[InspectorColorChannelCount] = {FieldValue(*allocator), FieldValue(*allocator),
                                                     FieldValue(*allocator),
                                                     FieldValue(*allocator)};
    InspectorMemberValue members[InspectorColorChannelCount];
    for (uint32 index = 0; index < InspectorColorChannelCount; ++index) {
        if (auto converted = NumberToField(kind, channels[index], values[index]); !converted) {
            WarnHandleError(handle, "edit", converted.Error());
            return;
        }

        members[index] =
            InspectorMemberValue{.member = InspectorColorMembers[index], .value = &values[index]};
    }

    if (auto set = handle.SetMembers(members); !set) {
        WarnHandleError(handle, "edit", set.Error());
    }
}

} // namespace rocks::editor
