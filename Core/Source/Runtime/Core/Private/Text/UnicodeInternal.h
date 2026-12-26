#pragma once

#include "UnicodeTables.generated.h"

#include <Core/Text/Unicode.h>

// 생성 표(UnicodeTables.generated.h)를 읽는 함수다. Unicode.cpp와 CaseMapping.cpp가 함께 쓴다.
namespace rocks::detail::unicode {

// 정규화·대소문자 함수가 받는 입력 byte의 상한이다.
inline constexpr usize MaxInputBytes = usize{64} << 20;

// 코드 포인트의 속성 레코드다(비트 자리는 생성 표의 주석). 0x10FFFF를 넘으면 미할당 레코드다.
inline uint32 PropertyRecord(char32_t point) noexcept {
    if (point > 0x10FFFF) {
        return static_cast<uint32>(GeneralCategory::Cn) << 8;
    }

    const uint32 block = PropertyStage1[point >> 8];
    return PropertyRecords[PropertyBlocks[block * 256u + (point & 0xFFu)]];
}

inline uint32 CombiningClassOf(char32_t point) noexcept {
    return PropertyRecord(point) & 0xFFu;
}

// 완전 정규 분해 항목이다. 분해가 없거나 Hangul 음절이면 null이다.
inline const DecompositionEntry* FindDecomposition(char32_t point) noexcept {
    usize low = 0;
    usize high = DecompositionEntriesCount;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const uint32 code = DecompositionEntries[middle].codePoint;
        if (code == point) {
            return &DecompositionEntries[middle];
        }

        if (code < point) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

// 구간 표에서 한 글자의 대응을 찾는다. 없으면 그대로다.
template <usize Count>
char32_t MapCaseRange(const CaseRange (&ranges)[Count], char32_t point) noexcept {
    usize low = 0;
    usize high = Count;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const CaseRange& range = ranges[middle];
        if (point < range.first) {
            high = middle;
        } else if (point > range.last) {
            low = middle + 1;
        } else {
            return (point - range.first) % range.stride != 0
                       ? point
                       : static_cast<char32_t>(static_cast<int64>(point) + range.delta);
        }
    }

    return point;
}

// 입력 상한과 UTF-8을 보고 코드 포인트 범위를 돌려준다. 오류: 상한 초과 Overflow, 잘못된 UTF-8
// InvalidArgument.
inline Result<CodePointRange> CheckedCodePoints(StringView input) noexcept {
    if (input.ByteCount() > MaxInputBytes) {
        return Result<CodePointRange>::Failure(ErrorCode::Overflow);
    }

    return input.TryCodePoints();
}

} // namespace rocks::detail::unicode
