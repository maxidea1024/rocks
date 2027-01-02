#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 범주 행 높이다: 글 한 줄(16)과 둘레 여백 4(UE SMessageLogCategoryListRow).
inline constexpr float MessageLogCategoryRowHeight = 24.0f;

// Message Log 왼쪽 범주 목록의 행이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D5 —
// UE SMessageLog 범주 목록 행). listing 표시 이름과, 메시지가 있으면 그 수다("이름 (수)"). UI
// 스레드에서만 쓴다.
class MessageLogCategoryRow final : public ui::Element {
    ROCKS_UI_ELEMENT(MessageLogCategoryRow, ui::Element)

public:
    MessageLogCategoryRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~MessageLogCategoryRow() noexcept override;

    // 글 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // item의 이름과 메시지 수로 바꾼다. 오류: Initialize 전 NotReady, 셰이핑 오류.
    Result<void> Bind(ui::TableItem item, const Text& name, usize messageCount) noexcept;

    ui::TextLabel* NameLabel() const noexcept {
        return name_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::TextLabel> name_;
    bool initialized_ = false;
};

} // namespace rocks::editor
