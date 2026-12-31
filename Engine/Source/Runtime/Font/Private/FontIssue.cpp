#include <Font/FontFaceIssue.h>
#include <Font/FontIssue.h>

namespace rocks {

const char* DescribeFontIssue(FontIssue::Kind kind) noexcept {
    using Kind = FontIssue::Kind;
    switch (kind) {
    case Kind::EmptyDefaultTypeface:
        return "the default typeface has no entries";
    case Kind::EmptySubTypeface:
        return "the sub typeface is missing or has no entries";
    case Kind::RepeatedEntryName:
        return "an earlier entry of the typeface has the same name";
    case Kind::UnreadableFace:
        return "the font face is missing or can't be read";
    case Kind::SubFaceOutOfRange:
        return "the font file has no face with this index";
    case Kind::SubFaceCountUnknown:
        return "the face index was not checked because the number of faces in the file is unknown";
    case Kind::ScalingNotPositive:
        return "the scaling factor is not a positive number";
    case Kind::InvalidCharacterRange:
        return "the character range is reversed or goes past U+10FFFF";
    case Kind::EmptyCulture:
        return "the culture name is empty";
    case Kind::RepeatedCulture:
        return "the culture is listed twice";
    case Kind::DefaultSizeOutOfRange:
        return "the default size is outside 1 to 1000";
    case Kind::UnreadablePage:
        return "the page texture is missing or can't be read";
    case Kind::CharacterPageOutOfRange:
        return "the character is on a page that doesn't exist";
    case Kind::NegativeCharacterBox:
        return "the character box has a negative position or size";
    case Kind::InvalidCodePointMapping:
        return "the code point goes past U+10FFFF or maps to a character that doesn't exist";
    case Kind::MetricNotFinite:
        return "a font metric is not finite";
    case Kind::CharacterMetricNotFinite:
        return "the width of the character is not finite";
    case Kind::PageInfoMismatch:
        return "the page sizes don't match the pages";
    case Kind::CharacterOutsidePage:
        return "the character box goes past the page";
    case Kind::InvalidDistanceFieldRadius:
        return "the distance field radius is negative or not finite";
    case Kind::PageSizeChanged:
        return "the page texture has another size than when the font was baked; reimport the font";
    case Kind::PageContentChanged:
        return "the pixels of the page texture changed after the font was baked";
    }

    return "unknown problem";
}

const char* FontIssuePartName(FontIssue::Part part) noexcept {
    using Part = FontIssue::Part;
    switch (part) {
    case Part::Font:
        return "font";
    case Part::DefaultTypeface:
        return "default typeface";
    case Part::FallbackTypeface:
        return "fallback typeface";
    case Part::SubTypeface:
        return "sub typeface";
    case Part::Prebaked:
        return "prebaked data";
    }

    return "unknown part";
}

const char* DescribeFontFaceIssue(FontFaceIssue issue) noexcept {
    switch (issue) {
    case FontFaceIssue::AscentOutOfRange:
        return "the ascent override is outside -100 to 100";
    case FontFaceIssue::DescentOutOfRange:
        return "the descent override is outside -100 to 100";
    case FontFaceIssue::StrikeHeightOutOfRange:
        return "the strikethrough height is outside 0 to 100 percent";
    case FontFaceIssue::InvalidDistanceField:
        return "a distance field resolution is outside 8 to 256 or an override mode is unknown";
    }

    return "unknown problem";
}

} // namespace rocks
