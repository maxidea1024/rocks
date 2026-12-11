#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector4.h>
#include <UiCore/Geometry.h>
#include <UiCore/Rendering/UiTexture.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 유리 명령 하나가 합치는 모양 수 상한이다(Docs/Design/UiToolkit 43.7절 — 넘으면 명령을 나눈다).
inline constexpr uint32 MaxGlassGroupShapes = 8;

// 거리장 모양의 spread(필드 화소)를 정하는 여유와 하한이다(43.8절 4 — 상한은
// MaxGlassFieldSpreadPixels). spread = clamp(ceil(합칠 거리 x 배율) + 여유, 하한, 상한)이다. 안쪽
// 거리는 그림 전체에서 정확해 턱·띠 폭은 넣지 않는다(43.10절 9).
inline constexpr uint32 GlassFieldSpreadMarginPixels = 2;
inline constexpr uint32 MinGlassFieldSpreadPixels = 4;

// 벡터 이미지 거리장의 화소 크기 단위다(43.10절 8). 크기를 이 배수로 올려, 크기 애니메이션이
// 프레임마다 거리장을 새로 만들지 않게 한다(늘어난 만큼은 축별 distanceScale이 맞춘다).
inline constexpr uint32 GlassFieldSizeStepPixels = 16;

// 합쳐지는 유리 그룹의 키다(43.7절 2). 0은 혼자 그리는 유리이고, 그룹 요소마다 0 아닌 번호 하나를
// 받는다.
using GlassGroupKey = uint64;
inline constexpr GlassGroupKey NoGlassGroup = 0;

// 거리장 모양의 풀린 거리장 자리다(43.8절 4 — PaintList::TryAddGlass가 채운다).
//   - resource: R16Float 거리장 페이지(값은 필드 화소 단위 부호 거리, 안쪽 음수).
//   - uv: 페이지 안 그림 영역(가장자리 spread 띠 제외)의 정규 좌표. 띠는 uv 바깥 같은 페이지에
//   있다.
//   - distanceScale: 축마다 필드 화소 → 명령 공간 단위(rect 크기 / 화소 크기 — 43.10절 7).
//   - spreadPixels: 띠 폭(필드 화소). 셰이더는 uv를 이만큼 넓혀 자른다.
struct GlassShapeField {
    SlotHandle resource{};
    Box2<float> uv{};
    Vec2 distanceScale{};
    float spreadPixels = 0.0f;
    bool operator==(const GlassShapeField&) const noexcept = default;
};

// 쿠킹된 거리장 텍스처 모양이다(43.8절 16 — 텍스처 에셋 거리장, AssetSystem 12.18 TP8).
//   - texture: R16Float 거리장 텍스처의 UI id(null이면 텍스처 모양이 아니다). 크기는
//   contentSize + 2·spreadPixels다.
//   - contentSize: 여백을 뺀 원래 그림 크기(texel). rect에 이 영역을 잇는다.
//   - spreadPixels: 둘레 여백 폭(texel). 바깥 거리는 이만큼까지만 정확하다.
// 요소는 에셋 해석기(UiAssetState::distanceField)에서 받은 값을 그대로 넣는다.
struct GlassFieldTexture {
    UiTextureId texture{};
    Vec2 contentSize{};
    float spreadPixels = 0.0f;
    bool operator==(const GlassFieldTexture&) const noexcept = default;
};

// 유리 모양 하나다(43.7절 2·43.8절 4). rect는 명령 공간(그룹 지역, 혼자면 자기 지역)의 사각형이고,
// cornerRadius는 모서리 반경(왼쪽 위부터 시계 방향, 지역 단위), opacity는 이 모양의 효과 세기다.
// fieldImage가 있으면 그 벡터 이미지를 rect에 그린 덮임의 거리장이, fieldTexture가 있으면 그 쿠킹
// 거리장 텍스처를 rect에 이은 것이 모양이다(둘 중 하나만, cornerRadius는 0이어야 한다). field는
// 기록이 채우는 칸이라 주는 값은 쓰지 않는다.
struct GlassShape {
    Box2<float> rect{};
    Vec4 cornerRadius{};
    float opacity = 1.0f;
    VectorImageKey fieldImage{};
    GlassFieldTexture fieldTexture{};
    GlassShapeField field{};
    bool operator==(const GlassShape&) const noexcept = default;
};

// 기록된 모양이 거리장 모양인지다(43.8절 16). 출처(fieldImage·fieldTexture)가 무엇이든 기록이
// field를 채우므로 풀린 거리장 자원으로 판정한다 — 렌더 상수·CPU 기준이 같은 판정을 쓴다.
inline bool IsGlassFieldShape(const GlassShape& shape) noexcept {
    return !shape.field.resource.IsNull();
}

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
// 앞 shapeCount개만 의미가 있다. fieldResource는 거리장 모양들이 읽는 페이지 하나다(해석 모양만이면
// 빈 값 — 43.8절 5).
struct GlassDraw {
    GlassStyle style{};
    SlotHandle fieldResource{};
    uint32 shapeCount = 0;
    GlassShape shapes[MaxGlassGroupShapes]{};
    bool operator==(const GlassDraw&) const noexcept = default;
};

} // namespace rocks::ui
