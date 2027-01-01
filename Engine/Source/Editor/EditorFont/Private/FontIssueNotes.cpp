#include "FontIssueNotes.h"

#include "FontIssueText.h"

#include <Core/Move.h>
#include <Localization/Loc.h>

// Docs/Design/Font 17.10절.
namespace rocks::editor {

namespace {

namespace font_issue_notes_file {

constexpr TextLiteral TwoReasonsText = Loc("FontEditor.Issues.TwoReasons", "{First}\n{Second}");

bool IsIssueOf(const FontIssue& issue, const FontFamilyRef& family) noexcept {
    switch (issue.part) {
    case FontIssue::Part::DefaultTypeface:
        return family.kind == FontFamilyKind::Default;
    case FontIssue::Part::FallbackTypeface:
        return family.kind == FontFamilyKind::Fallback;
    case FontIssue::Part::SubTypeface:
        return family.kind == FontFamilyKind::Sub && family.subIndex == issue.subTypeface;
    case FontIssue::Part::Font:
    case FontIssue::Part::Prebaked:
        return false;
    }

    return false;
}

} // namespace font_issue_notes_file

} // namespace

using namespace font_issue_notes_file;

FontIssueCell CellOfFontIssue(const FontIssue& issue) noexcept {
    // 종류가 늘면 빠지지 않게 default를 두지 않는다.
    switch (issue.kind) {
    case FontIssue::Kind::EmptyDefaultTypeface:
    case FontIssue::Kind::EmptySubTypeface:
        return FontIssueCell::Family;
    case FontIssue::Kind::RepeatedEntryName:
    case FontIssue::Kind::UnreadableFace:
    case FontIssue::Kind::SubFaceOutOfRange:
    case FontIssue::Kind::SubFaceCountUnknown:
        return FontIssueCell::Entry;
    case FontIssue::Kind::ScalingNotPositive:
        // 미리 구운 글꼴의 배율은 Details에 있다.
        return issue.part == FontIssue::Part::FallbackTypeface ||
                       issue.part == FontIssue::Part::SubTypeface
                   ? FontIssueCell::Scaling
                   : FontIssueCell::Details;
    case FontIssue::Kind::InvalidCharacterRange:
        return FontIssueCell::Range;
    case FontIssue::Kind::EmptyCulture:
    case FontIssue::Kind::RepeatedCulture:
        return FontIssueCell::Cultures;
    case FontIssue::Kind::DefaultSizeOutOfRange:
        return FontIssueCell::Details;
    case FontIssue::Kind::UnreadablePage:
    case FontIssue::Kind::PageInfoMismatch:
    case FontIssue::Kind::PageSizeChanged:
    case FontIssue::Kind::PageContentChanged:
    case FontIssue::Kind::CharacterOutsidePage:
    case FontIssue::Kind::NegativeCharacterBox:
    case FontIssue::Kind::CharacterMetricNotFinite:
        return FontIssueCell::Page;
    case FontIssue::Kind::CharacterPageOutOfRange:
    case FontIssue::Kind::InvalidCodePointMapping:
    case FontIssue::Kind::MetricNotFinite:
    case FontIssue::Kind::InvalidDistanceFieldRadius:
        return FontIssueCell::Pages;
    }

    return FontIssueCell::Pages;
}

void FontIssueNotes::Add(const Text& reason, bool isError) noexcept {
    hasError = hasError || isError;
    Text joined = text.IsEmpty()
                      ? reason.Clone()
                      : Text::Format(TwoReasonsText, {{"First", text}, {"Second", reason}});
    if (joined.IsValid()) {
        text = Move(joined);
    }
}

FontIssueNotes CollectFontIssues(Span<const FontIssue> issues, const FontFamilyRef& family,
                                 FontIssueCell cell, uint32 item) noexcept {
    FontIssueNotes notes;
    const bool usesItem = cell == FontIssueCell::Entry || cell == FontIssueCell::Range;
    uint32 seen = 0;
    for (const FontIssue& issue : issues) {
        const uint32 bit = 1u << static_cast<uint32>(issue.kind);
        if (CellOfFontIssue(issue) != cell || !IsIssueOf(issue, family) ||
            (usesItem && issue.item != item) || (seen & bit) != 0) {
            continue;
        }

        seen |= bit;
        notes.Add(Text(FontIssueText(issue.kind)), IsFontError(issue.kind));
    }

    return notes;
}

} // namespace rocks::editor
