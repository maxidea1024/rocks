#pragma once

#include <Base/Types.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 미리 보기가 가는 방향이다.
enum class AnimationPreviewDirection : uint8 {
    Forward,
    Reverse
};

// 자리가 있는 재생의 조작이다(Docs/Design/AnimationBlend 10.7.2, 10.11.1절): 방향, 한 프레임,
// 처음과 끝, 반복, 자리. 블렌드와 컴포지션의 미리 보기가 구현하고
// AnimationPreviewControl::Timeline으로 준다. 자리는 0(처음)부터 1(끝)까지의 비율이다. 창이 내용을
// 놓은 뒤에는 CanSeek이 거짓이고 조작은 아무 일도 하지 않는다.
//
// 사용 예(재생 줄의 명령):
//   if (AnimationPreviewTimeline* const timeline = control.Timeline()) {
//       timeline->Play(AnimationPreviewDirection::Reverse);
//   }
//
// 스레드: UI 스레드 전용이다.
class AnimationPreviewTimeline {
public:
    // 옮길 시간이 있는지다. 거짓이면 막대, 한 프레임, 처음과 끝을 끈다. 재생과 반복은 켜 둔다.
    virtual bool CanSeek() const noexcept = 0;

    // 재생해도 시간이 가지 않는 까닭이다. 재생 단추를 끄고 툴팁에 보인다. 시간이 갈 수 있으면 빈
    // 글이다.
    virtual Text WhyStill() const noexcept {
        return Text();
    }

    // 지금 자리다. 옮기려고 기다리는 자리가 있으면 그것이고, 없으면 캐릭터의 마지막 자리다.
    virtual double Position() const noexcept = 0;

    // 멈추고 position의 자세를 보인다. 범위를 벗어난 값은 끝에 맞춘다. CanSeek이 거짓이면
    // 무동작이다.
    virtual void Seek(double position) noexcept = 0;

    // 멈추고 재생하는 구간의 처음이나 끝으로 간다. 구간이 전체가 아니면 0이나 1이 아니다.
    // CanSeek이 거짓이면 무동작이다.
    virtual void ToStart() noexcept = 0;
    virtual void ToEnd() noexcept = 0;

    // 자리를 보이는 글이다(예: "0.46 / 1.10 s"). 보일 것이 없으면 빈 글이다.
    virtual Text PositionText() const noexcept = 0;
    // 그 글의 툴팁이다. 없으면 빈 글이다.
    virtual Text PositionToolTip() const noexcept = 0;

    // 마지막으로 정한 방향이다. 멈춰 있어도 남는다.
    virtual AnimationPreviewDirection Direction() const noexcept = 0;

    // direction으로 재생한다. 그 방향의 끝에 멈춰 있으면 반대쪽 끝에서 시작한다.
    virtual void Play(AnimationPreviewDirection direction) noexcept = 0;

    // 멈추고 한 프레임 뒤로 간다.
    virtual void StepBackward() noexcept = 0;

    virtual bool IsLooping() const noexcept = 0;
    virtual void SetLooping(bool isLooping) noexcept = 0;

protected:
    ~AnimationPreviewTimeline() noexcept = default;
};

} // namespace rocks::editor
