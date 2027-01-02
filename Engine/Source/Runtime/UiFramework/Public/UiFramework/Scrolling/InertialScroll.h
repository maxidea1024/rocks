#pragma once

#include <Core/Containers/Array.h>

namespace rocks::ui {

// 끌다가 놓은 뒤 내용이 미끄러지다 멈추는 속도다(Docs/Design/UiToolkit 38.8절 — UE
// FInertialScrollManager). 최근 0.1초에 옮긴 거리로 속도를 내고, 놓은 뒤에는 마찰로 줄인다. 거리의
// 단위와 부호는 쓰는 쪽이 정한다(목록은 스크롤 위치의 로컬 픽셀). 멈추려고 손을 세우면 표본이
// 0으로 채워져 미끄러지지 않으므로 끄는 동안에는 움직이지 않은 프레임도 넣는다.
//
// 사용 예(프레임 타이머 안):
//   if (dragging) {
//       glide.AddSample(movedThisFrame, seconds);
//   } else {
//       scroll += glide.Advance(seconds);
//   }
//
// 스레드: 게임 lane에서만 쓴다.
class ROCKS_UIFRAMEWORK_API InertialScroll final {
public:
    explicit InertialScroll(Allocator& allocator) noexcept;

    // 지난 표본에서 seconds가 지나는 동안 distance만큼 끌었다. 유한하지 않은 값은 버린다.
    void AddSample(float distance, double seconds) noexcept;
    // 속도를 seconds만큼 줄이고 그동안 옮길 거리를 돌려준다. 멈췄으면 0이다.
    float Advance(double seconds) noexcept;
    bool IsMoving() const noexcept;
    // 곧바로 멈추고 표본도 버린다(누름, 휠, 코드가 정한 스크롤).
    void Stop() noexcept;

private:
    struct Sample {
        float distance;
        double time;
    };
    Array<Sample> samples_;
    // 표본을 재는 시각이다(첫 표본이 0보다 크게 쌓는다).
    double clock_ = 0;
    // 1초에 옮기는 거리다.
    float velocity_ = 0;
};

} // namespace rocks::ui
