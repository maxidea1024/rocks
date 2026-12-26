#pragma once

#include "TranslationSortOrder.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/TextSourceState.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Frame;
class HeaderRow;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 번역 목록의 행 높이다(목록의 SetRowHeight와 행이 같이 쓴다).
inline constexpr float TranslationListRowHeight = 22.0f;

// 번역 목록의 행이다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙"). 상태 그림과 Key·Source·
// Translation 글자를 헤더의 열을 따라 놓는다. 바탕과 글자색은 목록이 맡는다(ListRowPainting::
// Styled). 줄바꿈은 빈칸으로 보인다. 목록이 행을 다시 쓴다. UI 스레드 전용이다.
class TranslationListRow final : public ui::Element {
    ROCKS_UI_ELEMENT(TranslationListRow, ui::Element)

public:
    // 행이 보일 값이다. Bind를 부르는 동안만 유효하면 된다.
    struct Content {
        StringView key;
        StringView source;
        StringView translation;
        TextSourceState state = TextSourceState::New;
        // 저장하지 않은 글이 있다. 상태 그림 대신 연필을 보인다.
        bool draft = false;
    };

    // header는 같은 목록의 헤더이고 열을 모두 더한 뒤다.
    TranslationListRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                       SharedPtr<ui::HeaderRow> header) noexcept;
    ~TranslationListRow() noexcept override;

    // 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // 값을 보인다. 오류: 셰이핑과 할당 오류.
    Result<void> Bind(const Content& content) noexcept;

    // 칸의 글자다(시험). State 열은 빈 값이다.
    StringView CellText(TranslationColumn column) const noexcept;

    bool ShowsDraft() const noexcept {
        return draft_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    static constexpr usize TextColumnCount = 3;

    Result<void> BindState(TextSourceState state, bool draft) noexcept;
    Result<void> BindCell(TranslationColumn column, StringView text) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::Frame> icon_;
    // Key·Source·Translation 차례다.
    SharedPtr<ui::TextLabel> cells_[TextColumnCount];
    bool draft_ = false;
};

} // namespace rocks::editor
