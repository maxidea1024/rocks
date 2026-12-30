#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>

namespace rocks::ui {

// 화면 색 읽기 한 번의 결과다(Docs/Design/UiToolkit 25.8절). position은 OS 화면 좌표(픽셀)의 커서
// 자리, color는 그 화소의 선형 색이다(sRGB 바이트를 디코딩 — UE GetScreenPixelColor는 감마 인자를
// 무시한다).
struct ScreenColorSample {
    IntVec2 position{};
    LinearColor color{};
};

} // namespace rocks::ui
