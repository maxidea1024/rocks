#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// Real이 아닌 시계(UiClock)의 시간
// 소스다(Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.1절 4항). 호스트(UiWorld
// 플레이어 화면 등)가 구현해 UiHostServices에 단다. 쓰는 쪽은 프레임마다 Seconds()를 읽어 지난
// 값과의 차이를 간격으로 쓴다.
//
// 사용 예(게임 시계):
//   class GameClockSource final : public UiClockSource {
//   public:
//       double Seconds() const noexcept override { return clock_->GameTimeSeconds(); }
//   };
//
// 스레드: 게임 lane에서만 읽는다.
class UiClockSource {
public:
    virtual ~UiClockSource() noexcept = default;

    // 지금까지 흐른 초다. 줄어들지 않아야 한다(줄면 쓰는 쪽이 Warning과 간격 0으로 다룬다).
    virtual double Seconds() const noexcept = 0;
};

} // namespace rocks::ui
