#pragma once

#include <Object/ObjectHandle.h>
#include <UiCore/PaintList.h>
#include <UiWorld/ShapedLabelPool.h>
#include <UiWorld/WorldWidgetPlayerView.h>

#include "ScreenCanvasFonts.h"
#include "ScreenCanvasImages.h"

namespace rocks {

class ScreenCanvasDrawing;
class ScreenCanvasMaterialCopies;
class ScreenHitList;
class World;

// ScreenCanvas가 그리는 곳이다. 모두 그리는 동안 살아 있다.
struct ScreenCanvasTarget {
    // 그리는 자리와 시점이다. render target이면 크기만 있다.
    const ui::WorldWidgetPlayerView& view;
    // 게임 창이나 render target의 픽셀로 기록한다.
    ui::PaintList& list;
    // 이번 프레임을 시작한(Begin) 저장소들이다. labels는 LabelSharing::PerFrame이다.
    ui::ShapedLabelPool& labels;
    ScreenCanvasImages& images;
    ScreenCanvasFonts& fonts;
    float dpiScale = 1.0f;
    // 그리는 플레이어와 그 번호다. render target이면 비어 있다.
    ObjectHandle player{};
    uint32 playerIndex = 0;
    // 그리는 World다.
    World* world = nullptr;
    // 눌림 영역을 넣는 곳이다. 플레이어의 화면이 아니면 null이다.
    ScreenHitList* hits = nullptr;
    // 그리기를 적어 되풀이하는 곳이다. render target에 그릴 때만 있다.
    ScreenCanvasDrawing* drawing = nullptr;
    // 그리는 런타임 머티리얼의 값을 담는 곳이다. drawing과 함께 있다.
    ScreenCanvasMaterialCopies* materials = nullptr;
};

} // namespace rocks
