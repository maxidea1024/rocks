#include "FontPageIssues.h"

#include "FontIssueText.h"

#include <Core/Move.h>
#include <Core/Optional.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontValidation.h>
#include <Font/PrebakedFontData.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>

// Docs/Design/Font 17.10절.
namespace rocks::editor {

namespace {

namespace font_page_issues_file {

constexpr TextLiteral RepeatedReasonText =
    Loc("FontEditor.Issues.RepeatedReason",
        "{Reason} ({Count, plural, one {# place} other {# places}})");

// 마지막 종류의 번호에 1을 더한 수다. 종류가 늘면 CellOfFontIssue의 switch가 컴파일 경고로 알린다.
constexpr usize KindCount = static_cast<usize>(FontIssue::Kind::PageContentChanged) + 1;

// issue가 보일 페이지다. 모르면 비어 있다.
Optional<usize> PageOf(const FontIssue& issue, const PrebakedFontData& data) noexcept {
    usize page = issue.item;
    switch (issue.kind) {
    case FontIssue::Kind::CharacterOutsidePage:
    case FontIssue::Kind::NegativeCharacterBox:
    case FontIssue::Kind::CharacterMetricNotFinite:
        if (issue.item >= data.characters.Size()) {
            return {};
        }

        page = data.characters[issue.item].pageIndex;
        break;
    case FontIssue::Kind::PageInfoMismatch:
        // 수가 다르면 어느 페이지의 잘못인지 알 수 없다.
        if (data.pageInfos.Size() != data.pages.Size()) {
            return {};
        }

        break;
    default:
        break;
    }

    return page < data.pages.Size() ? Optional<usize>(page) : Optional<usize>();
}

void AddReasons(Span<const uint32> counts, FontIssueNotes& notes) noexcept {
    for (usize index = 0; index < counts.Size(); ++index) {
        if (counts[index] == 0) {
            continue;
        }

        const auto kind = static_cast<FontIssue::Kind>(index);
        const Text reason(FontIssueText(kind));
        if (counts[index] == 1) {
            notes.Add(reason, IsFontError(kind));
            continue;
        }

        notes.Add(Text::Format(RepeatedReasonText,
                               {{"Reason", reason}, {"Count", static_cast<int64>(counts[index])}}),
                  IsFontError(kind));
    }
}

} // namespace font_page_issues_file

} // namespace

using namespace font_page_issues_file;

Result<void> CollectFontPageIssues(Span<const FontIssue> issues, const PrebakedFontData& data,
                                   FontPageIssues& out) noexcept {
    out.pages.Clear();
    out.general = {};
    out.hasEditedPages = false;

    // 페이지마다 종류별 수이고, 마지막 줄은 페이지를 모르는 것이다.
    const usize pageCount = data.pages.Size();
    Array<uint32> counts(out.pages.GetAllocator());
    if (auto sized = counts.TryResize((pageCount + 1) * KindCount); !sized) {
        return sized;
    }

    for (const FontIssue& issue : issues) {
        const FontIssueCell cell = CellOfFontIssue(issue);
        const usize kind = static_cast<usize>(issue.kind);
        if ((cell != FontIssueCell::Page && cell != FontIssueCell::Pages) || kind >= KindCount) {
            continue;
        }

        const Optional<usize> page =
            cell == FontIssueCell::Page ? PageOf(issue, data) : Optional<usize>();
        ++counts[(page ? *page : pageCount) * KindCount + kind];
        out.hasEditedPages =
            out.hasEditedPages || issue.kind == FontIssue::Kind::PageContentChanged;
    }

    for (usize page = 0; page < pageCount; ++page) {
        FontIssueNotes notes;
        AddReasons(Span<const uint32>(counts.Data() + page * KindCount, KindCount), notes);
        if (auto added = out.pages.TryPushBack(Move(notes)); !added) {
            return added;
        }
    }

    AddReasons(Span<const uint32>(counts.Data() + pageCount * KindCount, KindCount), out.general);
    return Result<void>::Success();
}

Result<void> ReadFontPageIssues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle font, FontPageIssues& out) noexcept {
    Array<FontIssue> found(out.pages.GetAllocator());
    if (auto checked = ValidateFont(registry, access, font, found); !checked) {
        return checked;
    }

    auto borrowed = registry.Resolve<Font>(access, font);
    const auto value = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    return value ? CollectFontPageIssues(found.View(), value.Value()->prebaked, out)
                 : Result<void>::Failure(value.Error());
}

} // namespace rocks::editor
