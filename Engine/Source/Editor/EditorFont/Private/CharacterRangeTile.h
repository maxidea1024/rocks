#pragma once

#include "CompositeFontPanelContext.h"
#include "FontIssueNotes.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Font/FontCodePointRange.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

class Button;
class EditableTextBox;
class Frame;
class SearchableComboBox;
class StackPanel;

} // namespace rocks::ui

namespace rocks::editor {

class FontIssueMarker;

// 문자 구간의 한 끝을 적는 방법이다.
enum class CodePointNotation : uint8 {
    Character,
    Hexadecimal,
    Decimal,
    // 끝 마커다(값 개수).
    Count
};

// 보조 typeface의 문자 구간 하나의 칸이다(Docs/Design/Font 17.5절 — UE SCharacterRangeEditor).
// Unicode 블록 콤보와, 처음과 끝을 글자·16진·10진으로 적는 칸 여섯을 둔다. 하나를 확정하면 나머지가
// 따라 바뀐다. 읽을 수 없는 글은 앞 값으로 되돌린다.
//
// 사용 예:
//   auto tile = SharedPtr<CharacterRangeTile>::TryMake(allocator, allocator, context);
//   if (auto built = tile.Value()->Initialize(); !built) { return built; }
//   (void)tile.Value()->Sync(family, index, notes);
//
// UI 스레드 전용이다.
class CharacterRangeTile final : public ui::SizeBox {
    ROCKS_UI_ELEMENT(CharacterRangeTile, ui::SizeBox)

public:
    CharacterRangeTile(Allocator& allocator, SharedPtr<CompositeFontPanelContext> context) noexcept;

    Result<void> Initialize() noexcept;

    // family의 index 번째 구간을 보인다. 값이 그대로면 적는 중인 글을 두고, 바뀌었으면 버린다.
    // 오류: 글자의 할당 실패.
    Result<void> Sync(const FontFamilyView& family, uint32 index,
                      const FontIssueNotes& notes) noexcept;

    const FontCodePointRange& Range() const noexcept {
        return range_;
    }

    void OnFocusWithinChanged(uint32 user, bool within) noexcept override;

    // 칸의 부품이다(시험).
    ui::SearchableComboBox* Blocks() const noexcept {
        return blocks_.Get();
    }

    ui::EditableTextBox* Box(bool isLast, CodePointNotation notation) const noexcept {
        return boxes_[isLast ? 1 : 0][static_cast<usize>(notation)].Get();
    }

    ui::Button* RemoveButton() const noexcept {
        return remove_.Get();
    }

    FontIssueMarker* Marker() const noexcept {
        return marker_.Get();
    }

private:
    static constexpr usize NotationCount = static_cast<usize>(CodePointNotation::Count);

    Result<void> BuildBlocks(ui::StackPanel& column) noexcept;
    Result<void> BuildBounds(ui::StackPanel& column) noexcept;
    Result<SharedPtr<ui::StackPanel>> BuildBound(bool isLast) noexcept;
    Result<void> BuildRemove(ui::StackPanel& column) noexcept;
    Result<void> ShowBounds() noexcept;
    Result<void> ShowBlock() noexcept;
    void FillBlocks() noexcept;
    void PickBlock(int32 index) noexcept;
    void CommitBound(bool isLast, CodePointNotation notation, StringView text) noexcept;
    void CommitRange(const FontCodePointRange& range) noexcept;

    Allocator& allocator_;
    SharedPtr<CompositeFontPanelContext> context_;
    FontFamilyRef family_{};
    uint32 index_ = 0;
    FontCodePointRange range_{};
    SharedPtr<ui::Frame> card_;
    SharedPtr<FontIssueMarker> marker_;
    SharedPtr<ui::SearchableComboBox> blocks_;
    // 처음과 끝, 적는 방법의 차례다.
    SharedPtr<ui::EditableTextBox> boxes_[2][NotationCount];
    SharedPtr<ui::Button> remove_;
    // 콤보에 모든 블록이 들었다. 펼치거나 초점이 들어오기 전에는 지금 블록의 이름만 있다.
    bool listsBlocks_ = false;
    // 초점이 이 칸 안에 있다. 닫힌 콤보의 ↑↓가 항목을 바로 고르므로 목록이 다 있어야 한다.
    bool hasFocus_ = false;
    // 부품이 range_를 보이고 있다.
    bool bound_ = false;
};

} // namespace rocks::editor
