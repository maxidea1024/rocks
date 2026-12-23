#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Frame;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class ComponentPicker;

// 줄 높이다(컴포넌트 트리 행과 같다).
inline constexpr float ComponentPickerRowHeight = 22.0f;

// 컴포넌트 더하기 목록의 줄이다(Docs/Design/RocksStrata 47.6.1절 7 — UE SComponentClassCombo의
// 묶음 제목과 항목): 묶음 제목(메뉴 제목과 같은 모양) 또는 [클래스 아이콘] [이름]. 목록이 줄을 다시
// 쓰므로 Bind가 항목마다 모양을 바꾼다. UI 스레드 전용이다.
class ComponentPickerRow final : public ui::Element {
    ROCKS_UI_ELEMENT(ComponentPickerRow, ui::Element)

public:
    ComponentPickerRow(Allocator& allocator, ComponentPicker& picker) noexcept;
    ~ComponentPickerRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 부르면 AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;
    // 줄 item을 보인다. 오류: 초기화 전이거나 모르는 키 NotReady, 셰이핑 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;

    // 보이는 글이다(시험 — 제목 줄이면 제목).
    StringView ShownText() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Allocator& allocator_;
    ComponentPicker& picker_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::TextLabel> title_;
    uint32 hoverCount_ = 0;
    bool heading_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
