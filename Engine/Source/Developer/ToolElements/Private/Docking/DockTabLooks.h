#pragma once

#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>

// DockTabLook이 쓰는 스타일을 찾는다. 도킹 영역·탭 머리·사이드바 단추가 같은 값을 쓴다.
namespace rocks::ui {

inline const DockTabStyle& DefaultStyleOfLook(DockTabLook look) noexcept {
    return look == DockTabLook::Major ? DefaultMajorDockTabStyle() : DefaultDockTabStyle();
}

// host의 활성 앱 스타일에서 찾고, 없으면 기본값이다.
inline const DockTabStyle& FindStyleOfLook(const UiHostServices& host, DockTabLook look) noexcept {
    const DockTabStyle* style = host.FindStyle<DockTabStyle>(
        look == DockTabLook::Major ? MajorDockTabStyleName : DockTabStyleName);
    return style != nullptr ? *style : DefaultStyleOfLook(look);
}

} // namespace rocks::ui
