#pragma once

#include <Core/Result.h>

namespace rocks::editor {

// 미리 보기가 이번 프레임에 애니메이션을 얼마나 진행할지 정한다(Docs/Design/AnimationGraph 23.5절):
// 재생, 멈춤, 한 프레임, 빠르기. World를 모른다. 멈춘 동안에도 프레임마다 Take를 부르고, 받은 0초로
// 진행한다. 그래야 바뀐 값이 자세에 나온다.
//
// 사용 예:
//   AnimationPreviewClock clock;
//   clock.SetPlaying(true);
//   preview.SetDrive(...[&](SkeletalMeshComponent& mesh, double seconds) noexcept {
//       return mesh.AdvanceInEditor(clock.Take(seconds, view.IsRealtime()));
//   });
//
// 스레드: UI 스레드 전용이다.
class AnimationPreviewClock {
public:
    // 한 프레임 앞으로가 가는 시간(초)이다.
    static constexpr double StepSeconds = 1.0 / 30.0;
    // 재생이 한 번에 가는 가장 긴 실제 시간(초)이다. 창이 멈췄다 돌아와도 애니메이션이 뛰지 않는다.
    static constexpr double MaxFrameSeconds = 0.1;

    bool IsPlaying() const noexcept {
        return isPlaying_;
    }

    // 재생하거나 멈춘다. 아직 쓰지 않은 한 프레임은 버린다.
    void SetPlaying(bool isPlaying) noexcept {
        isPlaying_ = isPlaying;
        steps_ = 0;
    }

    // 멈추고, 다음 Take가 한 프레임 가게 한다. 그 전에 여러 번 부르면 부른 수만큼 간다.
    void Step() noexcept;

    double Speed() const noexcept {
        return speed_;
    }

    // 빠르기를 정한다. 1이 제 빠르기다. 한 프레임에도 곱한다. 오류: 유한하지 않거나 0 이하
    // InvalidArgument(앞의 값이 남는다).
    Result<void> SetSpeed(double speed) noexcept;

    // realSeconds가 지난 이번 프레임에 진행할 시간(초)이다. isRealtime이 거짓이면 재생하지 않고 한
    // 프레임만 듣는다. 음수나 유한하지 않은 시간은 0으로 본다.
    double Take(double realSeconds, bool isRealtime) noexcept;

private:
    double speed_ = 1.0;
    uint32 steps_ = 0;
    bool isPlaying_ = false;
};

} // namespace rocks::editor
