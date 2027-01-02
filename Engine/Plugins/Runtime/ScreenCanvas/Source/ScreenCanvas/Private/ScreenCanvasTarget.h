#pragma once

#include <UiCore/PaintList.h>
#include <UiWorld/ScreenDrawContext.h>
#include <UiWorld/ShapedLabelPool.h>

#include "ScreenCanvasFonts.h"
#include "ScreenCanvasImages.h"

namespace rocks {

class World;

// ScreenCanvas가 그리는 곳이다. 모두 그리는 동안 살아 있다.
struct ScreenCanvasTarget {
    const ui::ScreenDrawContext& context;
    // 게임 창의 픽셀로 기록한다.
    ui::PaintList& list;
    // 이번 프레임을 시작한(Begin) 저장소들이다. labels는 LabelSharing::PerFrame이다.
    ui::ShapedLabelPool& labels;
    ScreenCanvasImages& images;
    ScreenCanvasFonts& fonts;
    float dpiScale = 1.0f;
    // 그리는 World다.
    World* world = nullptr;
};

} // namespace rocks
