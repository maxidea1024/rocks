#include "TagNameRules.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Span.h>
#include <Platform/Memory.h>
#include <Tags/TagId.h>

namespace rocks::tags {

namespace {

// 유도 id의 해시 앞머리다(NUL 포함 — DeriveTagGuid).
constexpr char TagGuidDerivationDomain[] = "rocks.tag";

// Guid 한 쪽(high·low)의 byte 수다.
constexpr usize TagGuidHalfBytes = 8;

bool IsTagNameCharacter(char character) noexcept {
    return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
           (character >= '0' && character <= '9') || character == '_';
}

char FoldTagNameCase(char character) noexcept {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a')
                                                : character;
}

int CompareTagNameLengths(usize left, usize right) noexcept {
    return left < right ? -1 : (left == right ? 0 : 1);
}

} // namespace

bool IsValidTagName(StringView name, const char** reason) noexcept {
    const char* problem = nullptr;
    if (name.IsEmpty()) {
        problem = "name is empty";
    } else if (name.ByteCount() > MaxTagNameBytes) {
        problem = "name is longer than 256 bytes";
    } else {
        usize segmentBytes = 0;
        uint32 depth = 1;
        for (const char character : name) {
            if (character == '.') {
                if (segmentBytes == 0) {
                    problem = "name has an empty segment";
                    break;
                }

                segmentBytes = 0;
                ++depth;
                if (depth > MaxTagDepth) {
                    problem = "name has more than 16 segments";
                    break;
                }
            } else if (IsTagNameCharacter(character)) {
                ++segmentBytes;
            } else {
                problem = "name contains a character other than A-Z, a-z, 0-9, '_' and '.'";
                break;
            }
        }

        if (problem == nullptr && segmentBytes == 0) {
            problem = "name has an empty segment";
        }
    }

    if (reason != nullptr) {
        *reason = problem;
    }

    return problem == nullptr;
}

Guid DeriveTagGuid(StringView name) noexcept {
    ContentHasher hasher;
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(TagGuidDerivationDomain),
                                    sizeof(TagGuidDerivationDomain)));
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()));
    const ContentHash hash = hasher.Finish();
    Guid id;
    for (usize index = 0; index < TagGuidHalfBytes; ++index) {
        id.high = (id.high << 8) | hash.bytes[index];
        id.low = (id.low << 8) | hash.bytes[TagGuidHalfBytes + index];
    }

    return id;
}

namespace detail {

int CompareTagNames(StringView left, StringView right) noexcept {
    const usize shared =
        left.ByteCount() < right.ByteCount() ? left.ByteCount() : right.ByteCount();
    if (shared != 0) {
        const int order = platform::MemoryCompare(left.Data(), right.Data(), shared);
        if (order != 0) {
            return order;
        }
    }

    return CompareTagNameLengths(left.ByteCount(), right.ByteCount());
}

int CompareTagNamesIgnoringCase(StringView left, StringView right) noexcept {
    const usize shared =
        left.ByteCount() < right.ByteCount() ? left.ByteCount() : right.ByteCount();
    for (usize index = 0; index < shared; ++index) {
        const auto leftByte = static_cast<uint8>(FoldTagNameCase(left.Data()[index]));
        const auto rightByte = static_cast<uint8>(FoldTagNameCase(right.Data()[index]));
        if (leftByte != rightByte) {
            return leftByte < rightByte ? -1 : 1;
        }
    }

    return CompareTagNameLengths(left.ByteCount(), right.ByteCount());
}

usize LastTagSeparator(StringView name) noexcept {
    for (usize index = name.ByteCount(); index != 0; --index) {
        if (name.Data()[index - 1] == '.') {
            return index - 1;
        }
    }

    return name.ByteCount();
}

} // namespace detail

} // namespace rocks::tags
