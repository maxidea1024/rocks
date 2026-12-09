#pragma once

#include <Core/Math/Rect.h>
#include <Core/Math/Vector4.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/GlassStyle.h>

namespace rocks::ui {

// 유리 명령 하나가 합치는 모양 수 상한이다(Docs/Design/UiToolkit 43.7절 — 넘으면 명령을 나눈다).
inline constexpr uint32 MaxGlassGroupShapes = 8;

// 합쳐지는 유리 그룹의 키다(43.7절 2). 0은 혼자 그리는 유리이고, 그룹 요소마다 0 아닌 번호 하나를
// 받는다.
using GlassGroupKey = uint64;
inline constexpr GlassGroupKey NoGlassGroup = 0;

// 유리 모양 하나다(43.7절 2). rect는 명령 공간(그룹 지역, 혼자면 자기 지역)의 사각형이고,
// cornerRadius는 모서리 반경(왼쪽 위부터 시계 방향, 지역 단위), opacity는 이 모양의 효과 세기다.
struct GlassShape {
    Box2<float> rect{};
    Vec4 cornerRadius{};
    float opacity = 1.0f;
    bool operator==(const GlassShape&) const noexcept = default;
};

// 유리 기록 하나의 값이다(PaintList 유리 풀 — 43.5절 1·43.7절 2).
//   - shape: 자기 모양. 혼자(group 0)면 TryAddGlass가 rect를 (0, 0, 기록 크기)로 채운다.
//   - opacity: 상속 불투명도를 곱한 효과 세기다(0 = 원본 그대로).
//   - group·space: 그룹 키와 그룹 공간(그룹 요소의 geometry). 혼자면 TryAddGlass가 space를 기록
//     geometry로 채운다. 같은 키·같은 clip·같은 스타일·같은 공간의 기록은 batch에서 합친다.
struct GlassPaint {
    GlassShape shape{};
    GlassStyle style{};
    float opacity = 1.0f;
    GlassGroupKey group = NoGlassGroup;
    Geometry space{};
    bool operator==(const GlassPaint&) const noexcept = default;
};

// batch의 유리 명령 하나다(DrawBatch::Glass — 43.7절 3). 모양마다 기록 opacity를 곱해 두고,
// 앞 shapeCount개만 의미가 있다.
struct GlassDraw {
    GlassStyle style{};
    uint32 shapeCount = 0;
    GlassShape shapes[MaxGlassGroupShapes]{};
    bool operator==(const GlassDraw&) const noexcept = default;
};

} // namespace rocks::ui
