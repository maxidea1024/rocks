#pragma once

#include <StateTree/Execution/StateTreeTickReason.h>

namespace rocks {

// tree가 다음에 돌아야 하는 때다(UE FStateTreeScheduledTick — Docs/Design/StateTree 9.13절).
// StateTreeExecutionContext::NextScheduledTick이 돌려주고, 노드가 AddScheduledTickRequest로
// 요청한다. 기본값은 Sleep이다.
//
// 사용 예(tree를 가진 쪽):
//   context.Tick(elapsed);
//   const StateTreeScheduledTick next = context.NextScheduledTick();
//   if (next.IsSleep()) { StopTicking(); } else { SetTickInterval(next.Seconds()); }
class StateTreeScheduledTick {
public:
    constexpr StateTreeScheduledTick() noexcept = default;

    // 밖의 일이 깨울 때까지 돌지 않는다(UE MakeSleep).
    static constexpr StateTreeScheduledTick Sleeping() noexcept {
        return StateTreeScheduledTick();
    }

    // frame마다 돈다(UE MakeEveryFrames).
    static constexpr StateTreeScheduledTick
    EveryFrame(StateTreeTickReason reason = StateTreeTickReason::None) noexcept {
        return StateTreeScheduledTick(Kind::EveryFrame, 0.0f, reason);
    }

    // 다음 frame에 한 번 돌고 다시 묻는다(UE MakeNextFrame).
    static constexpr StateTreeScheduledTick
    NextFrame(StateTreeTickReason reason = StateTreeTickReason::None) noexcept {
        return StateTreeScheduledTick(Kind::NextFrame, 0.0f, reason);
    }

    // seconds초 뒤에 돈다(UE MakeCustomTickRate). 0은 NextFrame이다. 음수나 유한하지 않은 값은
    // Error 로그 뒤 NextFrame이다.
    static ROCKS_STATETREE_API StateTreeScheduledTick
    After(float seconds, StateTreeTickReason reason = StateTreeTickReason::None) noexcept;

    constexpr bool IsSleep() const noexcept {
        return kind_ == Kind::Sleep;
    }

    constexpr bool IsEveryFrame() const noexcept {
        return kind_ == Kind::EveryFrame;
    }

    constexpr bool IsNextFrame() const noexcept {
        return kind_ == Kind::NextFrame;
    }

    constexpr bool IsAfter() const noexcept {
        return kind_ == Kind::After;
    }

    // After면 기다릴 시간(초, 0보다 크다)이고 나머지는 0이다.
    constexpr float Seconds() const noexcept {
        return seconds_;
    }

    constexpr StateTreeTickReason Reason() const noexcept {
        return reason_;
    }

    // 까닭만 바꾼 값이다.
    constexpr StateTreeScheduledTick WithReason(StateTreeTickReason reason) const noexcept {
        return StateTreeScheduledTick(kind_, seconds_, reason);
    }

    constexpr bool operator==(const StateTreeScheduledTick&) const noexcept = default;

private:
    enum class Kind : uint8 {
        Sleep,
        EveryFrame,
        NextFrame,
        After
    };

    constexpr StateTreeScheduledTick(Kind kind, float seconds, StateTreeTickReason reason) noexcept
        : seconds_(seconds), kind_(kind), reason_(reason) {
    }

    float seconds_ = 0.0f;
    Kind kind_ = Kind::Sleep;
    StateTreeTickReason reason_ = StateTreeTickReason::None;
};

} // namespace rocks
