#include "FontIssueText.h"

#include <Localization/Loc.h>

namespace rocks::editor {

TextLiteral FontIssueText(FontIssue::Kind kind) noexcept {
    // 종류가 늘면 여기서 빠지지 않게 default를 두지 않는다.
    switch (kind) {
    case FontIssue::Kind::EmptyDefaultTypeface:
        return Loc("FontEditor.Issue.EmptyDefaultTypeface",
                   "The default font family needs at least one font.");
    case FontIssue::Kind::EmptySubTypeface:
        return Loc("FontEditor.Issue.EmptySubTypeface",
                   "This sub-font family needs at least one font.");
    case FontIssue::Kind::RepeatedEntryName:
        return Loc("FontEditor.Issue.RepeatedEntryName",
                   "Another font of this font family already uses this name.");
    case FontIssue::Kind::UnreadableFace:
        return Loc("FontEditor.Issue.UnreadableFace",
                   "Choose a font face. The font face is empty or could not be read.");
    case FontIssue::Kind::SubFaceOutOfRange:
        return Loc("FontEditor.Issue.SubFaceOutOfRange",
                   "The font file has no face with this number.");
    case FontIssue::Kind::SubFaceCountUnknown:
        return Loc("FontEditor.Issue.SubFaceCountUnknown",
                   "The number of faces in the font file is not known. Reimport the font face to "
                   "check the face number.");
    case FontIssue::Kind::ScalingNotPositive:
        return Loc("FontEditor.Issue.ScalingNotPositive",
                   "The scaling factor must be greater than 0.");
    case FontIssue::Kind::InvalidCharacterRange:
        return Loc(
            "FontEditor.Issue.InvalidCharacterRange",
            "The first character must not come after the last one, and both must be U+10FFFF "
            "or lower.");
    case FontIssue::Kind::EmptyCulture:
        return Loc("FontEditor.Issue.EmptyCulture", "A culture name is empty.");
    case FontIssue::Kind::RepeatedCulture:
        return Loc("FontEditor.Issue.RepeatedCulture", "A culture is listed more than once.");
    case FontIssue::Kind::DefaultSizeOutOfRange:
        return Loc("FontEditor.Issue.DefaultSizeOutOfRange",
                   "The default size must be between 1 and 1000.");
    case FontIssue::Kind::UnreadablePage:
        return Loc("FontEditor.Issue.UnreadablePage",
                   "The page texture is empty or could not be read.");
    case FontIssue::Kind::CharacterPageOutOfRange:
        return Loc("FontEditor.Issue.CharacterPageOutOfRange",
                   "A character is on a page that does not exist.");
    case FontIssue::Kind::NegativeCharacterBox:
        return Loc("FontEditor.Issue.NegativeCharacterBox",
                   "A character has a negative position or size.");
    case FontIssue::Kind::InvalidCodePointMapping:
        return Loc("FontEditor.Issue.InvalidCodePointMapping",
                   "A code point has no character, or is above U+10FFFF.");
    case FontIssue::Kind::MetricNotFinite:
        return Loc("FontEditor.Issue.MetricNotFinite", "A font metric is not a number.");
    case FontIssue::Kind::CharacterMetricNotFinite:
        return Loc("FontEditor.Issue.CharacterMetricNotFinite",
                   "The advance of a character is not a number.");
    case FontIssue::Kind::PageInfoMismatch:
        return Loc("FontEditor.Issue.PageInfoMismatch",
                   "The page information does not match the pages. Bake the font again.");
    case FontIssue::Kind::CharacterOutsidePage:
        return Loc("FontEditor.Issue.CharacterOutsidePage",
                   "A character is outside of the page texture.");
    case FontIssue::Kind::InvalidDistanceFieldRadius:
        return Loc("FontEditor.Issue.InvalidDistanceFieldRadius",
                   "The distance field radius must be 0 or greater.");
    case FontIssue::Kind::PageSizeChanged:
        return Loc(
            "FontEditor.Issue.PageSizeChanged",
            "The size of the page texture changed after the font was baked. Another font may "
            "use the same texture. Bake the font again.");
    case FontIssue::Kind::PageContentChanged:
        return Loc("FontEditor.Issue.PageContentChanged",
                   "The page texture was edited after the font was baked.");
    }

    return Loc("FontEditor.Issue.Unknown", "This font has an invalid setting.");
}

} // namespace rocks::editor
