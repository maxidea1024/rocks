#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <UiCore/GlassPaint.h>

// Liquid glass 셰이더(Engine/Shaders/Private/Ui/UiGlass.rsf)와 같은 식의 CPU 기준이다(Docs/Design/
// UiToolkit 43.2–43.5절). 단위 시험과 UiDemo self-test가 GPU 결과를 이 값과 비교한다. 길이는 지역
// (local) 단위이고 거리는 모양 안쪽이 음수다.
namespace rocks::ui {

// 모서리 superellipse 지수 범위다(43.2절 — 매끄러움 0이 원호 2, 1이 5).
inline constexpr float GlassCornerExponentMin = 2.0f;
inline constexpr float GlassCornerExponentMax = 5.0f;
// 턱 단면의 0 근처 하한과 기울기 상한이다(가장자리 끝의 무한 기울기를 자른다 — 셰이더와 같은 값).
inline constexpr float GlassMinProfile = 1.0e-6f;
inline constexpr float GlassMaxSlope = 1.0e4f;

// 모서리 매끄러움 s ∈ [0, 1]의 superellipse 지수 2 + 3s다.
ROCKS_UIRENDER_API float GlassCornerExponent(float smoothing) noexcept;

// 반경 radius 모서리에 실제로 쓰는 매끄러움이다(43.2절 — 곡선이 (1 + s)r 뻗을 자리가 없으면
// 줄인다): clamp(min(s, halfShort / r - 1), 0, 1). halfShort는 짧은 변의 반이고 r이 그와 같으면(원·
// 캡슐) 0이다. r <= 0이면 0이다.
ROCKS_UIRENDER_API float GlassEffectiveSmoothing(float smoothing, float radius,
                                                 float halfShort) noexcept;

// 모양 위 한 점의 부호 있는 거리와 바깥 법선(지역, 단위 길이)이다.
struct GlassShapeSample {
    float distance = 0.0f;
    Vec2 normal{};
};

// 크기 size의 둥근 상자(모서리 반경 왼쪽 위부터 시계 방향, 매끄러움 smoothing)에서 지역 위치
// local의 거리·법선이다(43.2절). 반경은 짧은 변의 반으로 자르고, 지수는 모서리마다
// GlassEffectiveSmoothing으로 구한다.
ROCKS_UIRENDER_API GlassShapeSample SampleGlassShape(Vec2 local, Vec2 size, Vec4 cornerRadius,
                                                     float smoothing) noexcept;

// 섞은 법선 길이가 이보다 짧으면(두 모양 사이 안장점) 앞 모양 법선을 쓴다(셰이더와 같은 값).
inline constexpr float GlassMinNormalLength = 1.0e-6f;

// 합친 모양 위 한 점의 거리·법선·불투명도다(43.7절 1).
struct GlassGroupSample {
    float distance = 0.0f;
    Vec2 normal{};
    float opacity = 0.0f;
};

// 거리 distance인 모양의 소속도다(43.10절 2 — 셰이더 GlassMembership과 같은 식): 안쪽 1, 바깥
// mergeDistance에서 0으로 줄고, mergeDistance가 0이면 distance <= 0일 때만 1이다.
inline float GlassMembership(float distance, float mergeDistance) noexcept {
    if (mergeDistance > 0.0f) {
        const float value = 1.0f - distance / mergeDistance;
        return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    }

    return distance <= 0.0f ? 1.0f : 0.0f;
}

// 거리장 uv를 자를 때 들이는 텍셀 수이자 텍셀 가운데 위치다(반 텍셀 — 셰이더와 같은 값).
inline constexpr float GlassFieldTexelInset = 0.5f;

// 거리장 페이지의 CPU 값이다(43.8절 7). distances는 width x height 부호 거리(필드 화소, 첫 행이
// 위)다. 시험은 VectorImageAtlas::PagePixels의 half 값을 float로 풀어 준다.
struct GlassFieldPage {
    Span<const float> distances{};
    uint32 width = 0;
    uint32 height = 0;
};

// 거리장 모양(IsGlassFieldShape — field가 풀린 값)의 명령 공간 위치 local에서 거리·법선이다(43.8절
// 6·7 — UiGlassShape.rsh GlassFieldDistance와 같은 식). uv = lerp(field.uv, (local - rect.min) /
// rect 크기)를 field.uv를 spread 텍셀 넓히고 반 텍셀 들인 사각형으로 자르고 bilinear(텍셀 가운데
// 기준)로 읽은 필드 값 f를 축별 distanceScale s로 명령 공간에 옮긴다. ±1 텍셀 네 표본의 중심 차분
// 기울기 g를 정규화해 G = (g.x / s.x, g.y / s.y)로 두면 거리 f / |G|, 법선 G / |G|다(43.10절 7 —
// 늘린 텍스처도 맞다). g가 GlassMinNormalLength보다 짧으면 거리 f · min(s), 법선 0 벡터다. 거리는
// rect 상자 거리(반경 0)와 큰 쪽이다(상자가 이기면 상자 법선). page가 비었거나 width x height와
// 길이가 다르면 거리 NumericLimits<float>::Max()(덮지 않음)다.
ROCKS_UIRENDER_API GlassShapeSample SampleGlassFieldShape(Vec2 local, const GlassShape& shape,
                                                          const GlassFieldPage& page) noexcept;

// 명령 공간 위치 local에서 모양들(GlassShape::rect는 명령 공간)을 다항 smooth min(합칠 거리
// mergeDistance, 0이면 min)으로 차례로 접은 거리·법선·불투명도다(43.7절 1). 해석 모양은
// SampleGlassShape(local - rect.min, rect 크기, 반경, smoothing), 거리장 모양(IsGlassFieldShape —
// 벡터 이미지·텍스처 출처 모두)은
// SampleGlassFieldShape(local, 모양, fieldPage)를 쓴다. 모양이 없으면 거리
// NumericLimits<float>::Max(), 불투명도 0이다. 불투명도는 깊이로 섞지 않는다(43.10절 2):
// max(α_i · m_i) / max m_i(m = GlassMembership)이고, 모든 m이 0이면 가장 가까운 모양의 α다.
ROCKS_UIRENDER_API GlassGroupSample SampleGlassGroup(Vec2 local, Span<const GlassShape> shapes,
                                                     float smoothing, float mergeDistance,
                                                     const GlassFieldPage& fieldPage = {}) noexcept;

// 턱 위치 t ∈ [0, 1](가장자리 0)의 높이 H (1 - (1 - t)^4)^(1/4)다(43.3절).
ROCKS_UIRENDER_API float GlassBezelHeight(float t, float thickness) noexcept;

// 수직 시선이 턱에서 안쪽(-법선)으로 밀리는 거리다(43.3절 — h(t) tan(θ1 - θ2)). 모양 밖, 턱 폭·
// 두께 0, 굴절률 1이면 0이다.
ROCKS_UIRENDER_API float GlassRefractionOffset(float distance, float bezelWidth, float thickness,
                                               float refractiveIndex) noexcept;

// 빛 각도(도, 0 = 오른쪽, y 아래로 시계 방향)의 화면 단위 방향(빛이 오는 쪽)이다.
ROCKS_UIRENDER_API Vec2 GlassLightDirection(float degrees) noexcept;

// 가장자리 반사광 세기다(43.4절). screenNormal은 화면 공간 바깥 법선, lightDirection은
// GlassLightDirection 값이다. 띠 폭 0이면 0이다.
ROCKS_UIRENDER_API float GlassRimLight(float distance, Vec2 screenNormal, Vec2 lightDirection,
                                       float rimWidth, float intensity,
                                       float backIntensity) noexcept;

// 배경 색에 곱해 밝기를 상한 안으로 누르는 배율이다(43.12절). color는 채도·밝기를 적용한 배경(대상
// 값, premultiplied)이고 그 alpha가 a다. 밝기는 색마다 제곱해 Rec.709로 더한 것의 제곱근이라 대상
// 값에서도 색의 차이가 눈에 보이는 밝기와 맞는다. limit이 0이면 1이다.
ROCKS_UIRENDER_API float GlassHighlightScale(LinearColor color, float limit) noexcept;

// UiGlass.rsf UiGlassConstants다(128 byte — Graphics MaxDrawConstantBytes).
struct GlassShaderConstants {
    // 화면 변환(xy 배율, zw 더함)이다.
    Vec4 screen{};
    // xy = 결과가 덮는 화면 사각형 최소(대상 픽셀), zw = 1 / 그 사각형 크기다.
    Vec4 resultRect{};
    // x = 결과 줄인 배율 D, yz = 빛 방향, w = 반사광 띠 폭이다.
    Vec4 light{};
    // x = 모서리 매끄러움 s, y = 모양 수, z = 합칠 거리 k, w = 밝기 상한이다(불투명도는 모양마다
    // — 43.7절 4).
    Vec4 shape{};
    // x = 턱 폭, y = 두께, z = 굴절률, w = 분산이다.
    Vec4 optics{};
    LinearColor tint{};
    // x = 채도, y = 밝기, z = 빛 쪽 반사광, w = 반대쪽 반사광이다.
    Vec4 color{};
};

static_assert(sizeof(GlassShaderConstants) == 112, "UiGlassConstants is 112 bytes");

// UiGlass.rsf UiGlassShapes 상수 버퍼다(43.7절 4·43.8절 6 — 그리기별 SetConstantData). rects는
// 명령 공간(최소 x, 최소 y, 최대 x, 최대 y), radii는 모서리 반경(거리장 모양이면 xy = 축별
// distanceScale — 반경이 없다), opacity는 (모양 불투명도, 거리장 모양이면 1, spread 화소, 0),
// fields는 거리장 uv(최소 u, 최소 v, 최대 u, 최대 v)다. 앞 GlassShaderConstants::shape.y개만
// 읽는다.
struct GlassShapeConstants {
    Vec4 rects[MaxGlassGroupShapes]{};
    Vec4 radii[MaxGlassGroupShapes]{};
    Vec4 opacity[MaxGlassGroupShapes]{};
    Vec4 fields[MaxGlassGroupShapes]{};
};

inline constexpr uint32 GlassShapeConstantBytes = 512;
static_assert(sizeof(GlassShapeConstants) == GlassShapeConstantBytes, "UiGlassShapes is 512 bytes");

// 유리 명령 하나의 셰이더 상수를 만든다. resultRect·downsample은 흐림 사슬 결과(흐림 0이면 원본
// 배경 전체 — (0, 0, 1 / 폭, 1 / 높이), 1)다. 모양은 MakeGlassShapeConstants가 따로 싣는다.
ROCKS_UIRENDER_API GlassShaderConstants MakeGlassShaderConstants(Vec4 screen, Vec4 resultRect,
                                                                 float downsample,
                                                                 const GlassDraw& draw) noexcept;

// 유리 명령 하나의 모양 상수 버퍼 값이다(shapeCount를 MaxGlassGroupShapes로 자른다).
ROCKS_UIRENDER_API GlassShapeConstants MakeGlassShapeConstants(const GlassDraw& draw) noexcept;

} // namespace rocks::ui
