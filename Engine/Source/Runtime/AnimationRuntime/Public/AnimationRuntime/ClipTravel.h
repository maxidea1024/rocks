#pragma once

#include <Base/Types.h>

namespace rocks {

// 재생 하나가 한 번의 진행에서 클립을 지나간 구간이다. 시작과 끝 시간을 그대로 두므로 다음 진행이
// 같은 값에서 이어지고, 두 진행의 사이에서 이벤트를 잃거나 두 번 내지 않는다.
//
// 예(1초 클립): 0.75초에서 앞으로 0.5초를 반복 재생하면 {0.75, 0.25, 1}이고, 0.25초에서 뒤로
// 0.5초면 {0.25, 0.75, -1}이다. 반복 없이 0.25초에서 0.75초면 {0.25, 0.75, 0}이다.
struct ClipTravel {
    // 클립 시간(초)이다. 0에서 클립 길이까지다.
    double startSeconds = 0.0;
    double endSeconds = 0.0;
    // 끝에서 처음으로 넘어간 횟수다. 거꾸로 재생해 처음에서 끝으로 넘어갔으면 음수다. 0이면
    // startSeconds에서 endSeconds로 바로 간 것이다.
    int32 loops = 0;

    // 시간이 움직였는지다.
    bool Moved() const noexcept {
        return loops != 0 || startSeconds != endSeconds;
    }
};

} // namespace rocks
