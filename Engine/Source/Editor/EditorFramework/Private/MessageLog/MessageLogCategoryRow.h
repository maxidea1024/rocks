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

// 범주 행 높이다.
inline constexpr float MessageLogCategoryRowHeight = 22.0f;

// Message Log 왼쪽 범주 목록의 행이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D5 —
// UE SMessageLog 범주 목록 행). listing 표시 이름 한 줄이다. UI 스레드에서만 쓴다.
class MessageLogCategoryRow final : public ui::Element {
    ROCKS_UI_ELEMENT(MessageLogCategoryRow, ui::Element)

public:
    MessageLogCategoryRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~MessageLogCategoryRow() noexcept override;

    // 글 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // item의 이름으로 바꾼다. 오류: Initialize 전 NotReady, 셰이핑 오류.
    Result<void> Bind(ui::TableItem item, const Text& name) noexcept;
    void SetSelected(bool selected) noexcept;

    ui::TextLabel* NameLabel() const noexcept {
        return name_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::TextLabel> name_;
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
