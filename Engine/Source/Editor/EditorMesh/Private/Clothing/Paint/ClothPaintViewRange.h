#pragma once

#include "ClothPaintTool.h"

#include <Core/Containers/Span.h>

namespace rocks::editor {

struct ClothPaintSettings;

// 마스크 값을 색으로 옮기는 범위다. min이 검정, max가 흰색이다.
struct ClothPaintViewRange {
    float min = 0.0f;
    float max = 0.0f;
};

// 지금 설정의 보는 범위다(Docs/Design/MeshEditor 14.6절 7 — UE UClothPainterSettings::GetViewMin·
// GetViewMax). 직접 정한 범위거나, 자동이면 values(고른 마스크의 값)의 범위를 tool이 쓰는 값까지
// 넓힌 것이다. Smooth는 쓰는 값이 없어 마스크만 본다. 볼 값이 하나도 없으면 0–0이다. 0은 "칠하지
// 않음"으로 따로 보이므로 min은 1e-8 이상이다.
ClothPaintViewRange ClothPaintViewRangeOf(const ClothPaintSettings& settings, ClothPaintTool tool,
                                          Span<const float> values) noexcept;

} // namespace rocks::editor
