#pragma once

namespace rocks {

// 떨리는 값을 부드럽게 하되, 빨리 바뀌면 덜 거르는 필터의 설정이다. 단위는 Hz다.
struct OneEuroSettings {
    // 느리게 바뀔 때 남기는 진동수다. 작을수록 부드럽고 늦다.
    double cutoffFrequency = 1.5;
    // 값의 속도에 곱해 cutoffFrequency에 더한다.
    double responsiveness = 0.5;
    // 값의 속도를 거르는 진동수다.
    double velocityCutoffFrequency = 20.0;
};

} // namespace rocks
