#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Plume/PlumeAgeUpdateMode.h>

namespace rocks {

class PlumeSimulationHost;
class PlumeSystemInstance;

// 나이 갱신 기본값이다(UE UNiagaraComponent 생성자 — SeekDelta 1/30, MaxSimTime 33/1000).
inline constexpr float PlumeDefaultSeekDelta = 1.0f / 30.0f;
inline constexpr float PlumeDefaultMaxSimTime = 33.0f / 1000.0f;

// 컴포넌트 나이 갱신 상태다(Docs/Design/Plume/08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md
// 8.20.4절, PUD151 — UE UNiagaraComponent의 나이 값). World 없는 호스트 시험과 PU5h 컴포넌트가 같이
// 쓴다.
// - mode: 나이 갱신 방식.
// - desiredAge: 원하는 나이(초 — DesiredAge·DesiredAgeNoSeek).
// - lastHandledDesiredAge: DesiredAgeNoSeek가 마지막으로 따라간 원하는 나이.
// - seekDelta: 고정 틱이 아닐 때 seek step(초, 유한 > 0).
// - lockDesiredAgeDeltaTimeToSeekDelta: 참이면 DesiredAge가 늘 seekDelta step으로 간다(UE
//   bLockDesiredAgeDeltaTimeToSeekDelta).
// - maxSimTime: DesiredAge seek가 한 번에 쓸 최대 시간(초 — 0 이하면 끝까지, UE MaxSimTime).
// - timeDilation: TickDeltaTime 방식의 dt 배율(유한 ≥ 0 — UE CustomTimeDilation).
// - seeking: seek가 아직 끝나지 않았다(UE bIsSeeking — 렌더러가 읽는다).
//
// 사용 예:
//   PlumeAgeDriver driver;
//   driver.mode = PlumeAgeUpdateMode::DesiredAge;
//   driver.SeekToDesiredAge(2.0f);
//   host.SetSolo(*instance, true);
//   PlumeTickAgeDriver(host, *instance, driver, 1.0f / 60.0f);
struct PlumeAgeDriver {
    PlumeAgeUpdateMode mode = PlumeAgeUpdateMode::TickDeltaTime;
    float desiredAge = 0.0f;
    float lastHandledDesiredAge = 0.0f;
    float seekDelta = PlumeDefaultSeekDelta;
    bool lockDesiredAgeDeltaTimeToSeekDelta = true;
    float maxSimTime = PlumeDefaultMaxSimTime;
    float timeDilation = 1.0f;
    bool seeking = false;

    // 원하는 나이를 둔다(seek 중 아님 — UE SetDesiredAge).
    void SetDesiredAge(float age) noexcept {
        desiredAge = age;
        seeking = false;
    }

    // 원하는 나이로 seek한다(seek 중 — UE SeekToDesiredAge).
    void SeekToDesiredAge(float age) noexcept {
        desiredAge = age;
        seeking = true;
    }
};

// 컴포넌트 tick 하나의 나이 갱신이다(UE UNiagaraComponent::TickComponent 나이 분기 — 8.20.1절
// 테이블). 방식마다 host의 ManualTick·MultiTick과 instance.Activate(ResetAll — warmup 포함)를
// 부른다. 고정 틱 간격이 0 이하이거나 instance가 완료면 성공이고 아무것도 하지 않는다.
// 인자: deltaTime은 이 프레임 dt(초). instance는 solo여야 한다(UE 컴포넌트 tick은 solo일 때만).
// 오류: deltaTime·driver 값이 조건을 어기면 InvalidArgument, solo·이 호스트 인스턴스가 아니거나
// 지운 인스턴스거나 호스트 Tick·알림 중이면 WrongContext(이 셋은 아무것도 바꾸지 않는다).
// ManualTick·MultiTick·Activate 오류는 그대로 돌려준다.
// 수명: 처리기가 instance를 지우면 돌아온 뒤 instance는 없을 수 있다.
ROCKS_PLUME_API Result<void> PlumeTickAgeDriver(PlumeSimulationHost& host,
                                                PlumeSystemInstance& instance,
                                                PlumeAgeDriver& driver, float deltaTime) noexcept;

} // namespace rocks
