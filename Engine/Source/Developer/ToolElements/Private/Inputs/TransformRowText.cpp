#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <ToolElements/Inputs/TransformRowText.h>

namespace rocks::ui {

namespace {

// 행별 키 순서다(글자에 쓰는 순서). 회전은 P·Y·R이고 성분 번호는 Roll(0)·Pitch(1)·Yaw(2)다.
constexpr StringView VectorKeys[TransformComponentCount] = {"X=", "Y=", "Z="};
constexpr StringView RotatorKeys[TransformComponentCount] = {"P=", "Y=", "R="};
constexpr uint32 RotatorKeyComponents[TransformComponentCount] = {1, 2, 0};
constexpr uint32 VectorKeyComponents[TransformComponentCount] = {0, 1, 2};

bool IsNumberByte(char c) noexcept {
    return (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E';
}

// key가 낱말 앞에 있는 자리를 찾는다(앞 글자가 공백·쉼표·괄호이거나 글자 처음).
usize FindKey(StringView text, StringView key) noexcept {
    for (usize at = 0; at + key.ByteCount() <= text.ByteCount(); ++at) {
        bool match = true;
        for (usize i = 0; i < key.ByteCount() && match; ++i) {
            match = text.Data()[at + i] == key.Data()[i];
        }

        const bool boundary = at == 0 || text.Data()[at - 1] == ' ' || text.Data()[at - 1] == ',' ||
                              text.Data()[at - 1] == '(' || text.Data()[at - 1] == '\t';
        if (match && boundary) {
            return at;
        }
    }

    return IndexNone;
}

} // namespace

Result<void> FormatTransformRow(TransformRow row,
                                const Optional<double> (&values)[TransformComponentCount],
                                String& out) noexcept {
    for (const Optional<double>& value : values) {
        if (!value) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    StringBuilder<> text(out.GetAllocator());
    Result<void> written = Result<void>::Success();
    if (row == TransformRow::Rotation) {
        written = text.TryAppendFormat("P={:.6f} Y={:.6f} R={:.6f}", values[1].Value(),
                                       values[2].Value(), values[0].Value());
    } else {
        written = text.TryAppendFormat("X={:.3f} Y={:.3f} Z={:.3f}", values[0].Value(),
                                       values[1].Value(), values[2].Value());
    }

    if (!written) {
        return written;
    }

    return out.TryAppend(text.View());
}

Result<void> ParseTransformRow(TransformRow row, StringView text,
                               double (&values)[TransformComponentCount]) noexcept {
    const bool rotation = row == TransformRow::Rotation;
    const StringView* keys = rotation ? RotatorKeys : VectorKeys;
    const uint32* components = rotation ? RotatorKeyComponents : VectorKeyComponents;
    double parsed[TransformComponentCount] = {};
    for (uint32 k = 0; k < TransformComponentCount; ++k) {
        const usize at = FindKey(text, keys[k]);
        if (at == IndexNone) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        usize start = at + keys[k].ByteCount();
        usize end = start;
        while (end < text.ByteCount() && IsNumberByte(text.Data()[end])) {
            ++end;
        }

        auto number = TryParseDouble(StringView(text.Data() + start, end - start));
        if (!number) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        parsed[components[k]] = number.Value();
    }

    for (uint32 i = 0; i < TransformComponentCount; ++i) {
        values[i] = parsed[i];
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
