#pragma once

#include <Base/Types.h>

namespace rocks {

// 시각 원천이다(초 — Docs/Design/Plume/08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md 8.20.3절,
// PUD152). MultiTick의 maxSimTime(UE FPlatformTime::Seconds)을 잰다. function이 없으면 단조
// 시계다. 시험은 부를 때마다 늘어나는 가짜 원천을 넣어 멈추는 곳을 정한다(시간 운에 기대지 않는다).
// - function: context를 받아 지금 시각(초)을 돌려준다. 값은 줄어들지 않아야 한다.
// - context: function에 그대로 넘기는 포인터(가짜 원천의 상태 등).
//
// 사용 예:
//   struct FakeClock { double now = 0.0; };
//   FakeClock clock;
//   PlumeTimeSource source;
//   source.context = &clock;
//   source.function = [](void* context) noexcept {
//       FakeClock& fake = *static_cast<FakeClock*>(context);
//       fake.now += 0.01;
//       return fake.now;
//   };
//
// 수명: context는 원천을 쓰는 동안(호스트보다 오래) 살아야 한다.
struct PlumeTimeSource {
    using Function = double (*)(void* context) noexcept;

    Function function = nullptr;
    void* context = nullptr;
};

// source로 지금 시각(초)을 읽는다. function이 있으면 그 값, 없으면 단조 시계다(MonotonicNanoseconds
// / 1e9 — 시작점은 정해지지 않고 차만 뜻이 있다).
//   const double start = PlumeReadTime(source);
//   const bool late = PlumeReadTime(source) - start >= 0.033;
// 인자: source는 비어 있어도 된다. 오류: 없다(function이 돌려준 값을 그대로 돌려준다).
// 수명: function을 부르는 동안 source.context가 살아 있어야 한다.
ROCKS_PLUME_API double PlumeReadTime(const PlumeTimeSource& source) noexcept;

} // namespace rocks
