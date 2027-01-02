#pragma once

#include <UiCore/VectorImageKey.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class MenuPanel;

// 메뉴 위젯 칸(MenuBuilder::AddWidget — 라벨 + 임의 위젯, 예: 검색 입력)을 감싸는 틀이다(UE
// SWidgetBlock — Docs/Design/UiToolkit 19.5절). 포인터가 칸에 들어오면 패널에 알려 열린 하위 메뉴를
// 다른 항목 hover와 같은 지연(SubMenuClobberDelay) 뒤 닫고, 칸을 누르면(입력 칸 초점 등) 바로
// 닫는다. 바탕은 그리지 않는다. 패널은 이 칸의 부모라 칸보다 오래 산다.
class ROCKS_UIFRAMEWORK_API MenuWidgetSlot final : public Frame {
    ROCKS_UI_ELEMENT(MenuWidgetSlot, Frame)

public:
    // panel은 이 칸을 담는 메뉴 패널이다(null이면 하위 메뉴를 건드리지 않는 틀일 뿐이다).
    MenuWidgetSlot(Allocator& allocator, MenuPanel* panel) noexcept;

    // 항목 아이콘과 같은 자리에 흐린 색으로 그릴 아이콘이다(UE SWidgetBlock Icon). 칸 안쪽
    // 여백에서 그만큼을 비우는 것은 부르는 쪽이 한다. 빈 키면 그리지 않는다.
    void SetIcon(VectorImageKey icon, float left, float size) noexcept;

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    PointerReply OnPreviewPointerDown(const PointerEvent& event) noexcept override;

private:
    MenuPanel* panel_ = nullptr;
    VectorImageKey icon_{};
    float iconLeft_ = 0.0f;
    float iconSize_ = 0.0f;
};

} // namespace rocks::ui
