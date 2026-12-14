#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {
class Frame;
class TextLabel;
} // namespace rocks::ui

namespace rocks::editor {

class OutlinerActorPicker;

// Attach To 선택기의 후보 행이다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 19 — UE
// SSceneOutliner 선택기 행의 클래스 아이콘 + 보이는 이름). 바탕은 올렸을 때만 그리고 고름은 목록이
// 그린다. UI 스레드 전용이다.
class OutlinerActorPickerRow final : public ui::Element {
    ROCKS_UI_ELEMENT(OutlinerActorPickerRow, ui::Element)

public:
    OutlinerActorPickerRow(Allocator& allocator, OutlinerActorPicker& picker) noexcept;
    ~OutlinerActorPickerRow() noexcept override;

    // 아이콘·이름 칸을 만든다. 오류: 두 번 부르면 AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;
    // item(키 — 후보 차례 + 1)의 아이콘·이름을 보인다. 오류: 초기화 전이거나 없는 키 NotReady,
    // 이름 묶기 오류(Warning도 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    // 보이는 이름이다(self-check — 묶기 전이면 빈 글).
    StringView Name() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Allocator& allocator_;
    OutlinerActorPicker& picker_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::TextLabel> label_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool initialized_ = false;
};

} // namespace rocks::editor
