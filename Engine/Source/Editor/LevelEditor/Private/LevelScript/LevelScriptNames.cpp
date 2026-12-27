#include "LevelScriptNames.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace level_script_names_file {

namespace {

constexpr uint32 FirstNameNumber = 2;
constexpr StringView NameNumberSeparator = "V";
constexpr char LevelPathSeparator = '/';
constexpr usize NameNumberBytes = 16;

constexpr bool IsAsciiDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

constexpr bool IsAsciiLower(char value) noexcept {
    return value >= 'a' && value <= 'z';
}

constexpr bool IsAsciiNameByte(char value) noexcept {
    return IsAsciiDigit(value) || IsAsciiLower(value) || (value >= 'A' && value <= 'Z');
}

constexpr bool IsAscii(char value) noexcept {
    return static_cast<unsigned char>(value) < 0x80;
}

// Windows가 확장자가 붙어도 파일로 만들지 못하는 이름이다.
bool IsReservedName(StringView name, Allocator& scratch) noexcept {
    NameComponentError reason = NameComponentError::None;
    auto valid = ValidateNameComponent(name, scratch, &reason);
    return !valid && reason == NameComponentError::ReservedDeviceName;
}

Result<void> AppendNameNumber(uint32 number, String& name) noexcept {
    const StringView text = name.View();
    const bool digitEnd = !text.IsEmpty() && IsAsciiDigit(text.Data()[text.ByteCount() - 1]);
    StringBuilder<NameNumberBytes> suffix(name.GetAllocator());
    auto made =
        suffix.TryAppendFormat("{}{}", digitEnd ? NameNumberSeparator : StringView(), number);
    return made ? name.TryAppend(suffix.View()) : Move(made);
}

// source의 글자를 name에 옮긴다. ASCII가 아닌 글자를 버렸으면 참이다.
Result<bool> AppendNameLetters(StringView source, String& name) noexcept {
    bool dropped = false;
    bool pieceStart = true;
    for (usize index = 0; index < source.ByteCount(); ++index) {
        const char value = source.Data()[index];
        if (!IsAscii(value)) {
            dropped = true;
            continue;
        }

        if (!IsAsciiNameByte(value)) {
            pieceStart = true;
            continue;
        }

        const char letter =
            pieceStart && IsAsciiLower(value) ? static_cast<char>(value - 'a' + 'A') : value;
        if (auto added = name.TryAppend(StringView(&letter, 1)); !added) {
            return Result<bool>::Failure(added.Error());
        }

        pieceStart = false;
    }

    return Result<bool>::Success(dropped);
}

} // namespace

} // namespace level_script_names_file

using namespace level_script_names_file;

Result<void> MakeLevelScriptName(StringView source, StringView prefix,
                                 LevelScriptNameDraft& out) noexcept {
    LevelScriptNameDraft draft(out.text.GetAllocator());
    String letters(out.text.GetAllocator());
    auto dropped = AppendNameLetters(source, letters);
    if (!dropped) {
        return Result<void>::Failure(dropped.Error());
    }

    const StringView text = letters.View();
    draft.needsReview = dropped.Value() || text.IsEmpty();
    auto made = Result<void>::Success();
    if (text.IsEmpty() || IsAsciiDigit(text.Data()[0])) {
        made = draft.text.TryAssign(prefix);
    }

    if (made) {
        made = draft.text.TryAppend(text);
    }

    if (made && IsReservedName(draft.text.View(), draft.text.GetAllocator())) {
        made = AppendNameNumber(FirstNameNumber, draft.text);
    }

    if (made) {
        out = Move(draft);
    }

    return made;
}

Result<void> MakeLevelScriptPath(StringView levelPath, LevelScriptNameDraft& out) noexcept {
    LevelScriptNameDraft path(out.text.GetAllocator());
    LevelScriptNameDraft segment(out.text.GetAllocator());
    usize first = 0;
    for (usize index = 0; index <= levelPath.ByteCount(); ++index) {
        if (index < levelPath.ByteCount() && levelPath.Data()[index] != LevelPathSeparator) {
            continue;
        }

        const StringView source = levelPath.SliceBytes(first, index - first);
        first = index < levelPath.ByteCount() ? index + 1 : index;
        if (source.IsEmpty()) {
            continue;
        }

        auto added = MakeLevelScriptName(source, LevelScriptPathPrefix, segment);
        if (added && !path.text.View().IsEmpty()) {
            added = path.text.TryAppend(StringView(&LevelPathSeparator, 1));
        }

        if (added) {
            added = path.text.TryAppend(segment.text.View());
        }

        if (!added) {
            return added;
        }

        path.needsReview = path.needsReview || segment.needsReview;
    }

    if (path.text.View().IsEmpty()) {
        // 이름이 없는 레벨이다(아직 저장하지 않음).
        return MakeLevelScriptName({}, LevelScriptPathPrefix, out);
    }

    out = Move(path);
    return Result<void>::Success();
}

Result<void> PickLevelScriptName(StringView name, const LevelScriptNameQuery& taken,
                                 String& out) noexcept {
    if (!taken.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    String candidate(out.GetAllocator());
    if (auto copied = candidate.TryAssign(name); !copied) {
        return copied;
    }

    for (uint32 number = FirstNameNumber;
         IsReservedName(candidate.View(), out.GetAllocator()) || taken.Execute(candidate.View());
         ++number) {
        if (number == NumericLimits<uint32>::Max()) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto numbered = candidate.TryAssign(name);
        if (numbered) {
            numbered = AppendNameNumber(number, candidate);
        }

        if (!numbered) {
            return numbered;
        }
    }

    out = Move(candidate);
    return Result<void>::Success();
}

} // namespace rocks::editor
