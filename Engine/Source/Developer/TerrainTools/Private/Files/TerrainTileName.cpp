// 타일 파일 이름의 자리 표시(Docs/Design/Terrain 7.9.5절 — UE FLandscapeTiledImage의 정규식 대신).
#include "TerrainTileName.h"

#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

constexpr usize TileTokenBytes = 3;

// 이보다 긴 수는 자리가 아니다(int32에 들고, 타일 수의 상한보다 훨씬 크다).
constexpr usize TileMaxDigits = 9;

bool IsTileDigit(char character) noexcept {
    return character >= '0' && character <= '9';
}

StringView TileTextFrom(StringView text, usize start) noexcept {
    return StringView(text.Data() + start, text.ByteCount() - start);
}

} // namespace

TerrainTileName TerrainTileName::Parse(StringView pattern) noexcept {
    TerrainTileName name;
    usize tokens = 0;
    usize literalStart = 0;
    const auto addLiteral = [&](usize end) noexcept {
        if (end > literalStart) {
            name.parts_.PushBack(
                {.literal = StringView(pattern.Data() + literalStart, end - literalStart)});
        }
    };

    for (usize index = 0; index + TileTokenBytes <= pattern.ByteCount() && tokens < MaxTokens;) {
        const char* text = pattern.Data() + index;
        Part part;
        bool isToken = text[0] == '<' && text[2] == '>';
        switch (text[1]) {
        case 'x':
        case 'X':
            part.kind = PartKind::X;
            break;
        case 'u':
        case 'U':
            part.kind = PartKind::X;
            part.base = 1;
            break;
        case 'y':
        case 'Y':
            part.kind = PartKind::Y;
            break;
        case 'v':
        case 'V':
            part.kind = PartKind::Y;
            part.base = 1;
            break;
        default:
            isToken = false;
            break;
        }

        if (!isToken) {
            ++index;
            continue;
        }

        addLiteral(index);
        name.parts_.PushBack(part);
        name.hasX_ = name.hasX_ || part.kind == PartKind::X;
        name.hasY_ = name.hasY_ || part.kind == PartKind::Y;
        ++tokens;
        index += TileTokenBytes;
        literalStart = index;
    }

    addLiteral(pattern.ByteCount());
    return name;
}

bool TerrainTileName::Match(StringView fileName, IntVec2& position) const noexcept {
    return MatchFrom(0, fileName, {}, position);
}

bool TerrainTileName::MatchFrom(usize partIndex, StringView text, Captured captured,
                                IntVec2& position) const noexcept {
    if (partIndex == parts_.Size()) {
        if (!text.IsEmpty()) {
            return false;
        }

        position = captured.position;
        return true;
    }

    const Part& part = parts_[partIndex];
    if (part.kind == PartKind::Literal) {
        return text.ByteCount() >= part.literal.ByteCount() &&
               StringView(text.Data(), part.literal.ByteCount()) == part.literal &&
               MatchFrom(partIndex + 1, TileTextFrom(text, part.literal.ByteCount()), captured,
                         position);
    }

    const usize sign = !text.IsEmpty() && text.Data()[0] == '-' ? 1 : 0;
    usize end = sign;
    while (end < text.ByteCount() && IsTileDigit(text.Data()[end])) {
        ++end;
    }

    // 정규식의 욕심쟁이 반복과 같이 가장 긴 수부터 본다.
    bool& known = part.kind == PartKind::X ? captured.hasX : captured.hasY;
    int32& value = part.kind == PartKind::X ? captured.position.x : captured.position.y;
    const bool wasKnown = known;
    const int32 knownValue = value;
    for (; end > sign; --end) {
        if (end - sign > TileMaxDigits) {
            continue;
        }

        const auto parsed = TryParseInt32(StringView(text.Data(), end));
        if (!parsed) {
            continue;
        }

        const int32 found = parsed.Value() - part.base;
        if (wasKnown && found != knownValue) {
            continue;
        }

        known = true;
        value = found;
        if (MatchFrom(partIndex + 1, TileTextFrom(text, end), captured, position)) {
            return true;
        }
    }

    return false;
}

Result<void> TerrainTileName::AppendName(const IntVec2& position, String& out) const noexcept {
    for (const Part& part : parts_) {
        if (part.kind == PartKind::Literal) {
            if (auto added = out.TryAppend(part.literal); !added) {
                return added;
            }

            continue;
        }

        const int32 number = (part.kind == PartKind::X ? position.x : position.y) + part.base;
        StringBuilder<16> digits(out.GetAllocator());
        if (auto formatted = digits.TryAppendFormat("{}", number); !formatted) {
            return formatted;
        }

        if (auto added = out.TryAppend(digits.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
