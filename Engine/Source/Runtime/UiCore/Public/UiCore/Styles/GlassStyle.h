#pragma once

#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 유리 스타일의 등록 이름이다(Rocks 이름 — UE에는 대응 스타일이 없다, 43.6절). 앱이 같은 이름을
// 다시 등록하면 테마를 따르는 GlassSurface가 모두 바뀐다.
inline constexpr StringView GlassStyleName = "Glass";

// Liquid glass 값의 범위다(Docs/Design/UiToolkit 43장). 굴절률은 공기(1)부터, 분산은 채널별 굴절률
// 차이 비율이다.
inline constexpr float MinGlassRefractiveIndex = 1.0f;
inline constexpr float MaxGlassRefractiveIndex = 3.0f;
inline constexpr float MaxGlassDispersion = 0.2f;

// 기본 유리 값이다(43.6절 표 — Apple liquid glass와 비슷한 겉모습). 길이는 지역(local) 단위다.
inline constexpr float DefaultGlassBlurStrength = 4.0f;
inline constexpr float DefaultGlassBezelWidth = 14.0f;
inline constexpr float DefaultGlassThickness = 20.0f;
inline constexpr float DefaultGlassRefractiveIndex = 1.5f;
inline constexpr float DefaultGlassDispersion = 0.03f;
inline constexpr float DefaultGlassSaturation = 1.5f;
inline constexpr float DefaultGlassBrightness = 1.05f;
inline constexpr float DefaultGlassHighlightLimit = 0.0f;
inline constexpr LinearColor DefaultGlassTint{1.0f, 1.0f, 1.0f, 0.08f};
inline constexpr float DefaultGlassCornerSmoothing = 0.6f;
// 빛 각도는 화면 공간 도(0 = 오른쪽, y 아래로 시계 방향)이고 빛이 오는 쪽이다. 225는 왼쪽 위다.
inline constexpr float DefaultGlassLightAngle = 225.0f;
inline constexpr float DefaultGlassRimIntensity = 0.6f;
inline constexpr float DefaultGlassRimBackIntensity = 0.3f;
inline constexpr float DefaultGlassRimWidth = 1.5f;
// 합쳐지는 유리의 합칠 거리 k(지역 단위 — 43.7절 1)와 그 상한이다.
inline constexpr float DefaultGlassMergeDistance = 16.0f;
inline constexpr float MaxGlassMergeDistance = 256.0f;

// 유리 겉모습이다(Docs/Design/UiToolkit 43.3·43.4절). 멤버 기본값이 기본 스타일이다.
//
// - blurStrength: 뒤 배경 흐림 세기(BackgroundBlur 세기와 같은 픽셀 단위, 0은 흐리지 않음).
// - bezelWidth·thickness: 가장자리 둥근 턱 폭과 유리 두께(지역 단위). 둘 중 하나가 0이면 굴절이
//   없다.
// - refractiveIndex: 굴절률 [1, 3]. 1이면 굴절이 없다.
// - dispersion: 색 분산 [0, 0.2]. 채널별 굴절률이 R (1 - c), B (1 + c)배다.
// - saturation·brightness: 굴절한 배경의 채도·밝기 배율(1은 그대로, 0 이상).
// - highlightLimit: 배경이 이 밝기보다 밝아지지 않게 누르는 상한(0은 누르지 않음). 어두운 배경은
// 거의
//   그대로이고 밝을수록 상한에 다가간다. 위에 글을 두는 유리는 brightness를 낮추는 대신 이것을
//   쓴다 — brightness는 어두운 배경까지 어둡게 해 유리가 단색으로 보인다.
// - tint: 색조(a = 섞는 비율 [0, 1]).
// - cornerSmoothing: 모서리 매끄러움 [0, 1](0 = 원호, 1 = superellipse 지수 5).
// - lightAngle: 빛이 오는 화면 방향(도).
// - rimIntensity·rimBackIntensity·rimWidth: 빛 쪽·반대쪽 가장자리 반사광 세기와 띠 폭(지역 단위).
// - mergeDistance: 그룹 안 유리가 이어지는 거리 [0, 256](지역 단위, 0은 겹치기만 — 43.7절).
//
// 사용 예:
//   GlassStyle style;
//   style.tint = {0.2f, 0.4f, 1.0f, 0.15f};
//   if (!IsValidGlassStyle(style)) { /* 범위 밖 */ }
struct GlassStyle {
    float blurStrength = DefaultGlassBlurStrength;
    float bezelWidth = DefaultGlassBezelWidth;
    float thickness = DefaultGlassThickness;
    float refractiveIndex = DefaultGlassRefractiveIndex;
    float dispersion = DefaultGlassDispersion;
    float saturation = DefaultGlassSaturation;
    float brightness = DefaultGlassBrightness;
    float highlightLimit = DefaultGlassHighlightLimit;
    LinearColor tint = DefaultGlassTint;
    float cornerSmoothing = DefaultGlassCornerSmoothing;
    float lightAngle = DefaultGlassLightAngle;
    float rimIntensity = DefaultGlassRimIntensity;
    float rimBackIntensity = DefaultGlassRimBackIntensity;
    float rimWidth = DefaultGlassRimWidth;
    float mergeDistance = DefaultGlassMergeDistance;
    bool operator==(const GlassStyle&) const noexcept = default;
};

// 모든 값이 유한하고 위 범위 안인지다(음수 길이·세기, 범위 밖 굴절률·분산·매끄러움·색조 비율은
// false).
ROCKS_UICORE_API bool IsValidGlassStyle(const GlassStyle& style) noexcept;

} // namespace rocks::ui
