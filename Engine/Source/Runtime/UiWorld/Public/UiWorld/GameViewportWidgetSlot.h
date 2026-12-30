#pragma once

#include <UiFramework/Layout/AnchorCanvas.h>

namespace rocks {

class World;

// GameViewportUiSubsystem에 붙이는 Widget의 자리다(UE FGameViewportWidgetSlot —
// GameViewportSubsystem.h 22–45행, Docs/Design/UiToolkit 51.5절).
struct GameViewportWidgetSlot {
    // anchor·offset·정렬이다. 기본은 영역 전체를 채운다.
    ui::CanvasSlot layout{.anchorMax = {1, 1}, .offset = {}, .alignment = {}};
    // 같은 layer 안 Widget 사이의 z 순서다.
    float zOrder = 0;
    // world가 사라지면(EngineSubsystem::OnWorldDestroyed) 자동으로 뗀다. 켰으면 world가 있어야
    // 한다.
    bool autoRemoveOnWorldDestroyed = true;
    // 이 Widget의 World다(UE는 Widget의 GetWorld — Rocks Widget은 World를 모른다). 끈 slot은 비워도
    // 된다. World가 사라지면 표의 포인터를 지운다.
    World* world = nullptr;
};

} // namespace rocks
