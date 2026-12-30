#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <UiCore/ColorRef.h>

namespace rocks::ui {

// blur 0(단단한 그림자)을 그릴 때 쓰는 최소 σ다(로컬 단위 — Docs/Design/UiToolkit 45.3절 3항).
// 가장자리만 1화소 안쪽으로 부드럽다.
inline constexpr float MinBoxShadowSigma = 0.25f;
// 흐림 반경을 Gaussian σ로 바꾸는 나눗수다(CSS box-shadow — σ = blur / 2).
inline constexpr float BoxShadowBlurPerSigma = 2.0f;
// 그림자를 그리는 사각형이 그림자 상자 밖으로 σ의 몇 배까지 나가는지다(Gaussian 꼬리 — 3σ 밖은
// 0.15% 미만이다).
inline constexpr float BoxShadowSigmaExtent = 3.0f;

// 테마로 푼 상자 그림자다(PaintList::TryAddBoxShadow가 받는다).
struct PaintBoxShadow {
    Vec2 offset{};
    float blur = 0.0f;
    float spread = 0.0f;
    LinearColor color{0, 0, 0, 0};

    // 그릴 것이 있는지다(색 알파 > 0).
    constexpr bool IsVisible() const noexcept {
        return color.a > 0.0f;
    }

    // 값이 그릴 수 있는지다(모두 유한, blur 0 이상).
    bool IsValid() const noexcept {
        return offset.IsFinite() && math::IsFinite(blur) && blur >= 0.0f &&
               math::IsFinite(spread) && color.IsFinite();
    }

    // 셰이더가 쓰는 Gaussian σ다(blur 0이면 MinBoxShadowSigma).
    float Sigma() const noexcept {
        const float sigma = blur / BoxShadowBlurPerSigma;
        return sigma > MinBoxShadowSigma ? sigma : MinBoxShadowSigma;
    }

    bool operator==(const PaintBoxShadow&) const noexcept = default;
};

// 상자 그림자다(CSS box-shadow와 같은 뜻 — UE에는 없다, Docs/Design/UiToolkit 45.3절). 요소
// 사각형을 offset만큼 옮기고 spread만큼 키운 둥근 상자를 blur만큼 흐린다. 원래 상자 안에는
// 그리지 않는다(반투명 패널 아래로 그림자가 비치지 않게). 색이 투명이면 그림자가 없다.
//
// 사용 예(카드 아래 부드러운 그림자):
//   BoxShadow shadow{.offset = {0, 4}, .blur = 12,
//                    .color = ColorRef::Specified({0, 0, 0, 0.35f})};
//   brush.shadow = shadow;
struct BoxShadow {
    // 그림자 상자를 옮기는 양(로컬 단위)이다.
    Vec2 offset{};
    // 흐림 반경(로컬 단위)이다. 0 이상, σ = blur / 2다.
    float blur = 0.0f;
    // 그림자 상자를 사방으로 키우는 양이다. 음수면 줄인다.
    float spread = 0.0f;
    // 그림자 색이다. 기본은 투명(그림자 없음)이다.
    ColorRef color{ColorSource::Specified, ThemeSlot::White, LinearColor{0, 0, 0, 0}};

    // 그림자를 그리는지다(지정 색이면 알파 > 0, 테마·전경 색이면 풀어 봐야 알아 참이다).
    bool IsVisible() const noexcept {
        return color.source != ColorSource::Specified || color.value.a > 0.0f;
    }

    // 값이 그릴 수 있는지다(모두 유한, blur 0 이상, 색 유효).
    bool IsValid() const noexcept {
        return offset.IsFinite() && math::IsFinite(blur) && blur >= 0.0f &&
               math::IsFinite(spread) && color.IsValid();
    }

    // 테마와 문맥으로 색을 푼 그리기 값이다.
    PaintBoxShadow Resolve(const ThemeColors& theme,
                           const StyleColorContext& context) const noexcept {
        return {offset, blur, spread, color.Resolve(theme, context)};
    }

    bool operator==(const BoxShadow&) const noexcept = default;
};

} // namespace rocks::ui
