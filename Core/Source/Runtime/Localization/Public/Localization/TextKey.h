#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 코드 문구 키의 규칙이다(Docs/Design/Localization 4.3절). Loc(컴파일 때)과 저장된 CodeLiteral을
// 읽는 codec(실행 중)이 같은 규칙을 쓴다. codec 헤더가 consteval Loc까지 끌어오지 않도록 따로 둔다.
namespace rocks {

// 문구 키의 최대 byte 수다.
inline constexpr usize MaxTextKeyBytes = 128;

// 키 segment 구분자다.
inline constexpr char TextKeySegmentSeparator = '.';

// key가 코드 문구 키 문법(Segment ('.' Segment)*, Segment = [A-Za-z0-9_]+, MaxTextKeyBytes 이하)에
// 맞는지 본다. 실행 중 입력(저장된 CodeLiteral 키 등)을 검사할 때 쓴다(Loc은 컴파일 때 같은 규칙을
// 본다).
//
// 사용 예:
//   if (!IsValidTextKey(key)) { return Result<void>::Failure(ErrorCode::CorruptData); }
constexpr bool IsValidTextKey(StringView key) noexcept {
    if (key.IsEmpty() || key.ByteCount() > MaxTextKeyBytes) {
        return false;
    }

    bool segmentStart = true;
    for (usize index = 0; index < key.ByteCount(); ++index) {
        const char value = key.Data()[index];
        if (value == TextKeySegmentSeparator) {
            if (segmentStart) {
                return false;
            }

            segmentStart = true;
            continue;
        }

        if (static_cast<uint8>(value - 'a') > 25 && static_cast<uint8>(value - 'A') > 25 &&
            static_cast<uint8>(value - '0') > 9 && value != '_') {
            return false;
        }

        segmentStart = false;
    }

    return !segmentStart;
}

// 키의 영역(첫 segment — 첫 `.` 앞, 없으면 키 전체 — 4.3절)이다. 도구의 영역 줄·열과 키
// 보기(7.8절)가 쓴다. 뷰는 key를 빌린다.
//
// 사용 예:
//   TextKeyArea("Shell.Menu.File") == "Shell"
constexpr StringView TextKeyArea(StringView key) noexcept {
    for (usize index = 0; index < key.ByteCount(); ++index) {
        if (key.Data()[index] == TextKeySegmentSeparator) {
            return key.SliceBytes(0, index);
        }
    }

    return key;
}

} // namespace rocks
