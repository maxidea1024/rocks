#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 미리 보기의 빠르기로 고를 수 있는 것이다(Docs/Design/AnimationGraph 23.6절 — UE
// EAnimationPlaybackSpeeds). Playback 메뉴의 차례다.
enum class AnimationPreviewSpeedChoice : uint8 {
    Tenth,
    Quarter,
    Half,
    ThreeQuarters,
    Normal,
    Double,
    FiveTimes,
    TenTimes,
    // 사용자가 넣은 수다.
    Custom,
    Count
};

// 고른 빠르기와 사용자가 넣은 빠르기다. 1이 제 빠르기다. 다른 것을 골라도 넣은 수는 남는다.
//
// 사용 예:
//   AnimationPreviewSpeed speed;
//   speed.Choose(AnimationPreviewSpeedChoice::Half);
//   (void)clock.SetSpeed(speed.Value());
//   label = speed.Label(allocator);   // "x0.5"
class AnimationPreviewSpeed final {
public:
    // 멈추는 것은 일시정지가 하므로 0은 받지 않는다(23.11절).
    static constexpr double MinCustom = 0.01;
    // 칸을 끌 때의 끝이다. 친 값은 넘을 수 있다.
    static constexpr double MaxCustomSlider = 10.0;

    AnimationPreviewSpeedChoice Choice() const noexcept {
        return choice_;
    }

    void Choose(AnimationPreviewSpeedChoice choice) noexcept {
        choice_ = choice;
    }

    double Custom() const noexcept {
        return custom_;
    }

    // 수를 넣고 Custom으로 바꾼다. 오류: 유한하지 않거나 MinCustom보다 작음
    // InvalidArgument(그대로다).
    Result<void> SetCustom(double speed) noexcept;

    double Value() const noexcept;

    // "x1.0" 같은 지금 빠르기의 글이다. 0.25와 0.75만 소수 둘째 자리까지 보인다(UE와 같다).
    Text Label(Allocator& allocator) const noexcept;

    // 메뉴의 글이다. Custom이면 "xCustom"이다.
    static Text ChoiceLabel(AnimationPreviewSpeedChoice choice, Allocator& allocator) noexcept;

private:
    AnimationPreviewSpeedChoice choice_ = AnimationPreviewSpeedChoice::Normal;
    double custom_ = 1.0;
};

} // namespace rocks::editor
