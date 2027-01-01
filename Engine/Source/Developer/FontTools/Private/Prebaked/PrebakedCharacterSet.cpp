#include "../FontToolsLog.h"
#include "PrebakedCharacterSet.h"

#include <Core/Containers/BitArray.h>
#include <Core/Text/Unicode.h>
#include <TextLayout/Utf8.h>

namespace rocks::prebaked_font {

namespace {

constexpr uint32 CodePointCount = 0x110000;
constexpr uint32 FirstSurrogate = 0xD800;
constexpr uint32 SurrogateCount = 0x800;
constexpr StringView ByteOrderMark = "\xEF\xBB\xBF";

// Windows-1252의 0x80–0x9F 자리에 정의된 문자다. 0x81·0x8D·0x8F·0x90·0x9D는 비어 있다.
constexpr uint32 Windows1252Characters[] = {
    0x20AC, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030,
    0x0160, 0x2039, 0x0152, 0x017D, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
    0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x017E, 0x0178,
};
static_assert(sizeof(Windows1252Characters) / sizeof(uint32) == 27);

void AddRange(BitArray& set, uint32 first, uint32 last) noexcept {
    (void)set.TrySetRange(first, last - first + 1, true);
}

void AddDefaultRange(BitArray& set, FontImportCharacterSet characterSet) noexcept {
    switch (characterSet) {
    case FontImportCharacterSet::Ansi:
        AddRange(set, 0x00, 0x7F);
        AddRange(set, 0xA0, 0xFF);
        for (const uint32 codePoint : Windows1252Characters) {
            set[codePoint] = true;
        }

        break;
    case FontImportCharacterSet::Symbol:
        AddRange(set, 0x20, 0xFF);
        break;
    case FontImportCharacterSet::Default:
        AddRange(set, 0x00, 0xFF);
        break;
    }
}

// text의 문자를 set에 더한다. UTF-8이 아니면 거짓이다.
bool AddText(BitArray& set, StringView text) noexcept {
    if (!text.IsValidUtf8()) {
        return false;
    }

    char32_t codePoint = 0;
    for (usize offset = 0; offset < text.ByteCount();) {
        offset += text::DecodeUtf8(text, offset, codePoint);
        set[codePoint] = true;
    }

    return true;
}

Result<void> AddRanges(BitArray& set, Span<const FontCodePointRange> ranges) noexcept {
    for (const FontCodePointRange& range : ranges) {
        if (!IsValidCodePointRange(range)) {
            Log::Error(LogFontTools,
                       "The character range U+{First:04X} to U+{Last:04X} is not valid; the first "
                       "character must not be after the last one, and the last one can be U+10FFFF "
                       "at most",
                       range.first, range.last);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        AddRange(set, range.first, range.last);
    }

    return Result<void>::Success();
}

bool IsPrintable(uint32 codePoint) noexcept {
    switch (GetGeneralCategory(static_cast<char32_t>(codePoint))) {
    case GeneralCategory::Cc:
    case GeneralCategory::Cf:
    case GeneralCategory::Cs:
    case GeneralCategory::Cn:
    case GeneralCategory::Zl:
    case GeneralCategory::Zp:
        return false;
    default:
        return true;
    }
}

} // namespace

bool IsExpectedInFont(uint32 codePoint) noexcept {
    const GeneralCategory category = GetGeneralCategory(static_cast<char32_t>(codePoint));
    return category != GeneralCategory::Cc && category != GeneralCategory::Cf;
}

bool IsValidCodePointRange(const FontCodePointRange& range) noexcept {
    return range.first <= range.last && range.last < CodePointCount;
}

bool MayBeBlank(uint32 codePoint) noexcept {
    switch (GetGeneralCategory(static_cast<char32_t>(codePoint))) {
    case GeneralCategory::Zs:
    case GeneralCategory::Zl:
    case GeneralCategory::Zp:
    case GeneralCategory::Cc:
    case GeneralCategory::Cf:
        return true;
    default:
        return false;
    }
}

Result<void> SelectCharacters(const PrebakedFontImportOptions& options,
                              Span<const AssetImportSource> files, CharacterSet& out) noexcept {
    Allocator& allocator = out.codePoints.GetAllocator();
    BitArray named(allocator);
    BitArray selected(allocator);
    if (auto sized = named.TryResize(CodePointCount); !sized) {
        return sized;
    }

    if (auto sized = selected.TryResize(CodePointCount); !sized) {
        return sized;
    }

    if (!AddText(named, options.characters.View())) {
        Log::Error(LogFontTools, "characters is not valid UTF-8 text");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const AssetImportSource& file : files) {
        StringView text(reinterpret_cast<const char*>(file.bytes.Data()), file.bytes.Size());
        if (text.StartsWith(ByteOrderMark)) {
            text = text.SliceBytes(ByteOrderMark.ByteCount(),
                                   text.ByteCount() - ByteOrderMark.ByteCount());
        }

        if (!AddText(named, text)) {
            Log::Error(LogFontTools, "The character file '{Path}' is not valid UTF-8 text",
                       file.path);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    if (auto added = AddRanges(selected, options.unicodeRanges.View()); !added) {
        return added;
    }

    const bool nothingChosen = options.unicodeRanges.IsEmpty() && !named.Contains(true);
    if (nothingChosen || (options.includeAsciiRange && options.characters.IsEmpty())) {
        AddDefaultRange(selected, options.characterSet);
    }

    (void)selected.TrySetRange(FirstSurrogate, SurrogateCount, false);
    if (auto combined = selected.TryCombine(named, BitOperation::Or); !combined) {
        return combined;
    }

    out.codePoints.Clear();
    out.named.Clear();
    selected[MissingCharacter] = true;
    for (usize index = selected.Find(true); index < selected.Size();
         index = selected.Find(true, index + 1)) {
        const uint32 codePoint = static_cast<uint32>(index);
        if (codePoint != MissingCharacter && options.printableOnly && !IsPrintable(codePoint)) {
            continue;
        }

        if (auto added = out.codePoints.TryPushBack(codePoint); !added) {
            return added;
        }

        if (named[index]) {
            if (auto added = out.named.TryPushBack(codePoint); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::prebaked_font
