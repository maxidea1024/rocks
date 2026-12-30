#pragma once

#include "AnimationPreviewSpeed.h"

#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::editor {

class AnimationPreview;
class AnimationPreviewTimeline;

// 재생 줄, 메뉴, 단축키가 부르는 미리 보기의 조작이다(Docs/Design/AnimationGraph 23.6절).
// 편집기마다 구현한다. 멈춤과 한 프레임의 뜻이 편집기마다 다르기 때문이다. 명령과 메뉴는 이 객체를
// 약하게 잡는다. 창이 내용을 놓은 뒤에는 Preview가 null이고 조작은 아무 일도 하지 않는다.
//
// 사용 예(편집기의 미리 보기):
//   class AnimationGraphPreview final : public AnimationPreviewControl { ... };
//   (void)MapAnimationPreviewCommands(list, domain, WeakPtr<AnimationPreviewControl>(control));
//
// 스레드: UI 스레드 전용이다.
class AnimationPreviewControl {
public:
    AnimationPreviewControl() noexcept = default;
    virtual ~AnimationPreviewControl() noexcept = default;

    AnimationPreviewControl(const AnimationPreviewControl&) = delete;
    AnimationPreviewControl& operator=(const AnimationPreviewControl&) = delete;

    // LOD와 root motion은 여기서 바로 바꾼다. 놓은 뒤에는 null이다.
    virtual AnimationPreview* Preview() const noexcept = 0;

    // 자리가 있는 재생의 조작이다. 자리가 없는 에셋(애니메이션 그래프)이면 null이다. 이 객체와
    // 함께 산다.
    virtual AnimationPreviewTimeline* Timeline() noexcept {
        return nullptr;
    }

    const AnimationPreviewTimeline* Timeline() const noexcept {
        return const_cast<AnimationPreviewControl*>(this)->Timeline();
    }

    // 재생하는 것에 root motion이 있을 수 있는지다. 거짓이면 Root Motion을 고를 수 없고 Ignore로
    // 보인다.
    virtual bool HasRootMotion() const noexcept {
        return true;
    }

    // 재생 단추를 켤지다. 장면이 없으면 거짓이다.
    virtual bool CanPlay() const noexcept = 0;
    // 재생할 수 없는 까닭이다. 꺼진 재생 단추의 툴팁에 붙는다. 자리가 있는 재생이면 시간줄의 것을
    // 쓴다. 말할 것이 없으면 빈 글이다.
    virtual Text WhyStill() const noexcept {
        return Text();
    }

    virtual bool IsPlaying() const noexcept = 0;
    virtual void SetPlaying(bool isPlaying) noexcept = 0;
    // 멈추고 한 프레임 간다.
    virtual void StepForward() noexcept = 0;
    // 재생하는 것이 있는지다.
    virtual bool CanRestart() const noexcept = 0;
    // 처음부터 다시 시작한다. 재생하거나 멈춘 상태는 그대로다.
    virtual void Restart() noexcept = 0;

    virtual const AnimationPreviewSpeed& Speed() const noexcept = 0;
    virtual void ChooseSpeed(AnimationPreviewSpeedChoice choice) noexcept = 0;
    // 오류: AnimationPreviewSpeed::SetCustom의 것.
    virtual Result<void> SetCustomSpeed(double speed) noexcept = 0;

    // 메시의 후처리 그래프를 끌 수 있는지다. 후처리 그래프를 고치는 창이면 거짓이다.
    virtual bool CanTogglePostProcess() const noexcept = 0;
    virtual bool IsPostProcessShown() const noexcept = 0;
    virtual void ShowPostProcess(bool isShown) noexcept = 0;
};

} // namespace rocks::editor
