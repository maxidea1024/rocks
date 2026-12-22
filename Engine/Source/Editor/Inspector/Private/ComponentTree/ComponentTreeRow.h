#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class ComponentTreeView;

// 행 높이다(Outliner 행과 같다 — 트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다).
inline constexpr float ComponentTreeRowHeight = 22.0f;

// 컴포넌트 트리의 행이다(Docs/Design/RocksStrata 47.4절 — UE SSubobject_RowWidget): [들여쓰기 +
// 펼침 화살표] [클래스 아이콘] [이름]. 툴팁은 항목의 것이다. 목록이 행을 다시 쓰므로 Bind가
// 항목마다 칸을 바꾼다. 소유 스레드 전용이다.
class ComponentTreeRow final : public ui::Element {
    ROCKS_UI_ELEMENT(ComponentTreeRow, ui::Element)

public:
    ComponentTreeRow(Allocator& allocator, ComponentTreeView& view) noexcept;
    ~ComponentTreeRow() noexcept override;

    // 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // 항목 item의 칸으로 바꾼다(모델은 보기에서 읽는다). 오류: Initialize 전·모르는 키 NotReady,
    // 셰이핑 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;

    uint64 Key() const noexcept {
        return item_.key;
    }

    // 이름 글·아이콘 칸이다(시험).
    ui::TextLabel* Label() const noexcept;
    ui::Frame* Icon() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Allocator& allocator_;
    ComponentTreeView& view_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> label_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
