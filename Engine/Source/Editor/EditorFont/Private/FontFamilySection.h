#pragma once

#include "CompositeFontPanelContext.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Font/FontIssue.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class ActionButton;
class Button;
class EditableTextBox;
class InlineEditableText;
class StackPanel;
class TextLabel;
class WrapStack;

} // namespace rocks::ui

namespace rocks::editor {

class CharacterRangeTile;
class FontIssueMarker;
class FontScalingBox;
class TypefaceEntryTile;

// typeface 하나의 구역이다(Docs/Design/Font 17.5절 — UE STypefaceEditor·SSubTypefaceEditor). 머리글
// 줄 아래에 문자 구간 칸들(보조만)과 글꼴 칸들을 둔다. 종류는 만들 때 정해지고 바뀌지 않는다.
//
// 사용 예:
//   auto section = SharedPtr<FontFamilySection>::TryMake(allocator, allocator, context, kind);
//   if (auto built = section.Value()->Initialize(); !built) { return built; }
//   (void)section.Value()->Sync(family, issues);
//
// UI 스레드 전용이다.
class FontFamilySection final : public ui::Frame {
    ROCKS_UI_ELEMENT(FontFamilySection, ui::Frame)

public:
    FontFamilySection(Allocator& allocator, SharedPtr<CompositeFontPanelContext> context,
                      FontFamilyKind kind) noexcept;

    Result<void> Initialize() noexcept;

    // family와 그 검사 결과를 보인다. 칸의 수가 달라졌을 때만 칸을 더하거나 뺀다. 오류: 칸을
    // 만들거나 글자를 만들지 못함(다음 Sync가 이어서 맞춘다).
    Result<void> Sync(const FontFamilyView& family, Span<const FontIssue> issues) noexcept;

    // entry의 이름이나 보조 typeface의 이름을 고치기 시작한다. 없는 번호면 아무 일도 없다.
    void BeginRenameEntry(uint32 index) noexcept;
    void BeginRenameFamily() noexcept;

    const FontFamilyRef& Family() const noexcept {
        return family_;
    }

    // 구역의 부품이다(시험). 종류에 없는 부품은 null이다.
    usize EntryCount() const noexcept {
        return entries_.Size();
    }

    TypefaceEntryTile* EntryTile(usize index) const noexcept {
        return entries_[index].Get();
    }

    // 같은 칸을 스크롤에 넘길 때 쓴다.
    SharedPtr<ui::Element> EntryElement(usize index) const noexcept;

    usize RangeCount() const noexcept {
        return ranges_.Size();
    }

    CharacterRangeTile* RangeTile(usize index) const noexcept {
        return ranges_[index].Get();
    }

    ui::InlineEditableText* NameText() const noexcept {
        return name_.Get();
    }

    ui::EditableTextBox* CulturesBox() const noexcept {
        return cultures_.Get();
    }

    FontScalingBox* Scaling() const noexcept {
        return scaling_.Get();
    }

    ui::ActionButton* OverrideButton() const noexcept {
        return override_.Get();
    }

    ui::ActionButton* AddEntryButton() const noexcept {
        return addEntry_.Get();
    }

    ui::ActionButton* AddRangeButton() const noexcept {
        return addRange_.Get();
    }

    ui::Button* RemoveButton() const noexcept {
        return remove_.Get();
    }

    FontIssueMarker* Marker() const noexcept {
        return marker_.Get();
    }

private:
    Result<SharedPtr<ui::Element>> BuildHeader() noexcept;
    Result<void> BuildTitle(ui::WrapStack& line) noexcept;
    Result<void> BuildCultures(ui::WrapStack& line) noexcept;
    Result<void> BuildControls(ui::WrapStack& line) noexcept;
    Result<void> BuildRemove(ui::StackPanel& header) noexcept;
    Result<void> BuildTiles(ui::StackPanel& column) noexcept;
    Result<SharedPtr<ui::Element>> MakeOverrideMenu() noexcept;
    Result<void> SyncHeader(const FontFamilyView& family, Span<const FontIssue> issues) noexcept;
    Result<void> SyncEntries(const FontFamilyView& family, Span<const FontIssue> issues) noexcept;
    Result<void> SyncRanges(const FontFamilyView& family, Span<const FontIssue> issues) noexcept;
    // lines의 칸 수를 count로 맞춘다. 새 칸은 비어 있다.
    template <class Tile>
    Result<void> MatchTiles(ui::WrapStack& lines, const SharedPtr<ui::Element>& addTile,
                            Array<SharedPtr<Tile>>& tiles, usize count) noexcept;
    // 이름이 없는 보조 typeface가 보이는 이름이다.
    Result<void> WriteDefaultName(String& out) const noexcept;
    // 기본 typeface에 있고 여기에 없는 이름이 있는가다.
    bool HasOverridableName() const noexcept;
    void AddEntry() noexcept;
    void AddOverride(Name name) noexcept;
    void CommitName(StringView text) noexcept;
    void CommitCultures(StringView text) noexcept;

    Allocator& allocator_;
    SharedPtr<CompositeFontPanelContext> context_;
    FontFamilyRef family_{};
    SharedPtr<FontIssueMarker> marker_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::InlineEditableText> name_;
    SharedPtr<ui::StackPanel> culturesRow_;
    SharedPtr<FontIssueMarker> culturesMarker_;
    SharedPtr<ui::Frame> culturesFrame_;
    SharedPtr<ui::EditableTextBox> cultures_;
    // 칸이 보이는 언어 목록이다. 같으면 적는 중인 글을 두고 맞춘다.
    String shownCultures_;
    SharedPtr<FontScalingBox> scaling_;
    SharedPtr<ui::ActionButton> override_;
    SharedPtr<ui::Button> remove_;
    SharedPtr<ui::WrapStack> rangeTiles_;
    SharedPtr<ui::WrapStack> entryTiles_;
    // "더하기" 칸이다. 늘 줄의 끝이다.
    SharedPtr<ui::Element> addRangeTile_;
    SharedPtr<ui::Element> addEntryTile_;
    SharedPtr<ui::ActionButton> addRange_;
    SharedPtr<ui::ActionButton> addEntry_;
    Array<SharedPtr<CharacterRangeTile>> ranges_;
    Array<SharedPtr<TypefaceEntryTile>> entries_;
    bool culturesShown_ = false;
};

} // namespace rocks::editor
