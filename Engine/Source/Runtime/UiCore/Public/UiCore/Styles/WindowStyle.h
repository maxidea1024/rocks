#pragma once

#include <Core/Math/Vector4.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/TextStyle.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 직접 그린 창 테두리 스타일이다(UE FWindowStyle — Docs/Design/UiToolkit 9.1절 UW7b). 창 버튼은
// 버튼 스타일(올림 바탕)과 아이콘(전경색으로 tint)으로 그리고, 테두리는 바탕·2 px 틀·그 안쪽
// outlineInset 자리의 1 px 외곽선을 겹친다. 내용은 borderPadding 안에 둔다(최대화 중에는 틀·여백
// 없음).
struct WindowStyle {
    ButtonStyle controlButton{};
    ButtonStyle closeButton{};
    VectorImageKey minimizeIcon{};
    VectorImageKey maximizeIcon{};
    VectorImageKey restoreIcon{};
    VectorImageKey closeIcon{};
    // 전체 화면 중 최대화 자리의 아이콘이다(UE ExitFullscreenButtonStyle).
    VectorImageKey exitFullscreenIcon{};
    Vec2 buttonSize{};
    TextStyle title{};
    Vec4 titlePadding{};
    VectorImageKey appIcon{};
    Vec2 appIconSize{};
    Vec4 appIconPadding{};
    // 메뉴 막대와 메이저 탭이 있는 창의 큰 앱 아이콘이다(UE "AppIcon" — 제목 막대와 그 아래 탭 줄에
    // 걸친다). 그런 창의 제목 막대 높이는 largeIconBarHeight 이상이다.
    Vec2 largeAppIconSize{};
    Vec4 largeAppIconPadding{};
    float largeIconBarHeight = 0.0f;
    StyleBrush background{};
    StyleBrush border{};
    StyleBrush outline{};
    float outlineInset = 0.0f;
    Vec4 borderPadding{};
    bool operator==(const WindowStyle&) const noexcept = default;
};

} // namespace rocks::ui
