#pragma once

#include "../../Preview/AnimationPreviewTimeline.h"

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::editor {

// 이번 프레임에 캐릭터에 할 일이다.
struct AnimationBlendPlayStep {
    // 옮길 자리(0–1)다. 비어 있으면 옮기지 않는다.
    Optional<double> position;
    // 진행할 시간(초)이다. 멈춰 있어도 0이 아니다. 입력과 가중의 완화는 계속 가기 때문이다.
    double seconds = 0.0;
    // 재생 배율이다. 방향만 정한다.
    float rate = 1.0f;
    bool isPlaying = false;
    bool isLooping = true;
};

// 블렌드 미리 보기의 재생 상태다(Docs/Design/AnimationBlend 10.11.4절): 재생, 방향, 반복, 빠르기,
// 옮길 자리와 한 프레임. World를 모른다. 옮길 자리는 캐릭터가 화면에 없는 동안에도 남아 있다가 다음
// Take가 준다.
//
// 사용 예:
//   AnimationBlendPlayState state;
//   state.Seek(0.5);
//   const AnimationBlendPlayStep step = state.Take(seconds, isRealtime, mesh.Position(), length);
//   ...step대로 컴포넌트를 부르고 진행한 뒤, 끝에서 스스로 멈췄으면...
//   state.Pause();
//
// 자리는 0(처음)부터 1(끝)까지의 비율이고, 길이는 한 바퀴의 시간(초)이다. 스레드: UI 스레드
// 전용이다.
class AnimationBlendPlayState final {
public:
    bool IsPlaying() const noexcept {
        return isPlaying_;
    }

    AnimationPreviewDirection Direction() const noexcept {
        return direction_;
    }

    bool IsLooping() const noexcept {
        return isLooping_;
    }

    void SetLooping(bool isLooping) noexcept {
        isLooping_ = isLooping;
    }

    // direction으로 재생한다. position은 지금 보이는 자리(Position)다. 그 방향의 끝에 멈춰 있으면
    // 반대쪽 끝에서 시작한다.
    void Play(AnimationPreviewDirection direction, double position) noexcept;

    // 멈춘다. 옮길 자리는 남는다.
    void Pause() noexcept {
        isPlaying_ = false;
    }

    // 멈추고 position으로 간다. 앞에 쌓인 한 프레임은 버린다. 범위 밖은 끝에 맞추고, 유한하지 않은
    // 값은 무시한다.
    void Seek(double position) noexcept;

    // 멈추고 frames만큼 간다. 음수면 뒤로다. 여러 번 부르면 쌓인다.
    void Step(int32 frames) noexcept;

    // 빠르기를 정한다. 진행할 시간에 곱한다. 오류: 유한하지 않거나 0 이하 InvalidArgument.
    Result<void> SetSpeed(double speed) noexcept;

    // 보일 자리다. 옮기려고 기다리는 자리가 있으면 그것이고, 없으면 캐릭터의 마지막 자리 last다.
    double Position(double last, double length) const noexcept;

    // 이번 프레임에 할 일을 주고 옮길 자리를 비운다. realSeconds는 지난 실제 시간(초)이다.
    // isRealtime이 거짓이면 재생만 멈춘 것과 같다. length가 0이면 쌓인 한 프레임을 버린다.
    AnimationBlendPlayStep Take(double realSeconds, bool isRealtime, double last,
                                double length) noexcept;

    // 진행할 시간만 준다. 아직 재생할 블렌드가 없을 때 쓴다.
    double AdvanceSeconds(double realSeconds) const noexcept;

private:
    Optional<double> seek_;
    double speed_ = 1.0;
    int64 frames_ = 0;
    AnimationPreviewDirection direction_ = AnimationPreviewDirection::Forward;
    bool isPlaying_ = true;
    bool isLooping_ = true;
};

} // namespace rocks::editor
