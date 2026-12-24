#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <EditorFramework/DragDrop/EditorDropHint.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class Frame;
class InlineEditableText;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class ComponentTreeView;

// 행 높이다(Outliner 행과 같다 — 트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다).
inline constexpr float ComponentTreeRowHeight = 22.0f;

// 컴포넌트 트리의 행이다(Docs/Design/RocksStrata 47.4절 — UE SSubobject_RowWidget): [들여쓰기 +
// 펼침 화살표] [클래스 아이콘] [이름]. 툴팁은 항목의 것이다. 이름을 바꿀 수 있는 항목은 이름 칸이
// InlineEditableText이고 아니면 글이다(47.6.1절 8). 끌어 놓기는 보기에 묻는다. 목록이 행을 다시
// 쓰므로 Bind가 항목마다 칸을 바꾼다. 소유 스레드 전용이다.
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

    // 지금 보이는 이름 글과 아이콘 칸이다(시험).
    ui::TextLabel* Label() const noexcept;
    // 이름 편집 칸이다(이름을 바꿀 수 없는 항목이면 null).
    ui::InlineEditableText* Editor() const noexcept;
    ui::Frame* Icon() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

protected:
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    // 편집 칸은 푼 글을 쥐므로 언어가 바뀌면 다시 푼다.
    void ApplyTextContext(const ui::UiHostServices& host) noexcept override;

private:
    // 편집 칸에 name_을 풀어 보인다(편집 중이면 그대로 둔다).
    Result<void> ShowEditorName() noexcept;
    // 선택에 맞춰 이름 글자색을 다시 넣는다.
    void ApplyNameColor() noexcept;

    Allocator& allocator_;
    ComponentTreeView& view_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> label_;
    SharedPtr<ui::InlineEditableText> editor_;
    EditorDropHint hint_;
    // 항목의 이름과, 편집 칸에 보인 푼 글이다.
    Text name_;
    String shownName_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool renamable_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
