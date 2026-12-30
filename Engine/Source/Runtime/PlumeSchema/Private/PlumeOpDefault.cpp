#include <Core/Math/Float16.h>
#include <Core/Text/NumberText.h>
#include <Platform/Memory.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeOpDefault.h>

// 연산 표 핀 기본값 해석이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 PUD54).
namespace rocks {

namespace {

constexpr StringView OpDefaultSeparator = ",";
constexpr StringView OpDefaultTrue = "true";
constexpr StringView OpDefaultFalse = "false";
// bool 참의 저장 값이다(mask — 5.1절).
constexpr int32 OpDefaultBoolTrue = -1;

// text에서 다음 성분 하나를 떼어 낸다. 성분이 남지 않았으면 false다.
bool NextOpDefaultToken(StringView& rest, bool& exhausted, StringView& token) noexcept {
    if (exhausted) {
        return false;
    }

    StringView right;
    if (rest.Split(OpDefaultSeparator, token, right, StringComparison::CaseSensitive)) {
        rest = right;
    } else {
        token = rest;
        exhausted = true;
    }

    token = token.TrimAscii();
    return true;
}

Result<int32> ParseOpDefaultInt(PlumeTypeId type, StringView token) noexcept {
    if (type == PlumeTypes::Bool) {
        if (token == OpDefaultTrue) {
            return Result<int32>::Success(OpDefaultBoolTrue);
        }

        if (token == OpDefaultFalse) {
            return Result<int32>::Success(0);
        }

        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    return TryParseInt32(token);
}

} // namespace

Result<void> ParsePlumeOpDefault(PlumeTypeId type, StringView text, Array<uint8>& out) noexcept {
    out.Clear();
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !layout->IsDataSetType() || layout->valueBytes == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto resized = out.TryResize(layout->valueBytes); !resized) {
        return resized;
    }

    platform::MemoryZero(out.Data(), out.Size());
    if (text.IsEmpty()) {
        return Result<void>::Success();
    }

    StringView rest = text;
    bool exhausted = false;
    StringView token;
    for (const uint16 offset : layout->floatOffsets) {
        if (!NextOpDefaultToken(rest, exhausted, token)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto value = TryParseFloat(token);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const float stored = value.Value();
        platform::MemoryCopy(out.Data() + offset, &stored, sizeof(stored));
    }

    for (const uint16 offset : layout->int32Offsets) {
        if (!NextOpDefaultToken(rest, exhausted, token)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto value = ParseOpDefaultInt(type, token);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const int32 stored = value.Value();
        platform::MemoryCopy(out.Data() + offset, &stored, sizeof(stored));
    }

    for (const uint16 offset : layout->halfOffsets) {
        if (!NextOpDefaultToken(rest, exhausted, token)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto value = TryParseFloat(token);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const uint16 stored = Float16::FromFloat(value.Value()).bits;
        platform::MemoryCopy(out.Data() + offset, &stored, sizeof(stored));
    }

    // 성분보다 많은 값은 형식 오류다.
    if (NextOpDefaultToken(rest, exhausted, token)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks
