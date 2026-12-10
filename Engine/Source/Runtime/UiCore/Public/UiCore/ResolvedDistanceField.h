#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Math/Rect.h>

namespace rocks::ui {

// 거리장 spread(그림 둘레에 더 담는 띠, 필드 화소)의 상한이다(Docs/Design/UiToolkit 43.8절 3·4).
// 유리 턱·띠 폭·합칠 거리가 이보다 크면 그 바깥은 rect 상자 거리 하한으로 근사한다.
inline constexpr uint32 MaxGlassFieldSpreadPixels = 64;

// 벡터 이미지의 부호 거리장 자리다(43.8절 3). resource는 R16Float 텍스처(값은 필드 화소 단위
// 부호 거리, 안쪽 음수)이고, uv는 그 안에서 그림 영역(가장자리 spread 띠 제외)의 정규 좌표다.
// spread 띠는 uv 바깥 같은 텍스처 안에 있다. width·height는 그림 영역 화소 크기다.
struct ResolvedDistanceField {
    SlotHandle resource{};
    Box2<float> uv{{0, 0}, {1, 1}};
    uint32 width = 0;
    uint32 height = 0;
    uint32 spreadPixels = 0;
};

} // namespace rocks::ui
