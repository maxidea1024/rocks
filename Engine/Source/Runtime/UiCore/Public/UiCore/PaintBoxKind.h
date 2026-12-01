#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 그리기 기록의 종류다(Docs/Design/UiToolkit 30.2절). 상자는 정점 넷이고, 선·삼각형은 PaintList 점
// 풀의 (pointOffset, pointCount)를 가리킨다.
enum class PaintBoxKind : uint8 {
    Box,
    // 꺾은선이다(UE FSlateDrawElement::MakeLines).
    Lines,
    // 삼각형 목록(세 점마다 하나)이다 — 영역 채움.
    Mesh
};

} // namespace rocks::ui
