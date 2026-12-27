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

// 값 하나의 필터다(Docs/Design/PoseRetarget 4.2절 — UE FOneEuroScalarFilter).
class OneEuroFilter {
public:
    void Forget() noexcept {
        *this = {};
    }

    // 다음 값을 넣고 거른 값을 준다. 처음 값은 그대로 준다. deltaSeconds가 0이면 기억을 바꾸지
    // 않고 앞의 값을 준다. 앞의 값이 없으면 value다.
    double Update(double value, double deltaSeconds, const OneEuroSettings& settings) noexcept;

private:
    bool isStarted_ = false;
    double filtered_ = 0.0;
    double raw_ = 0.0;
    double speed_ = 0.0;
};

} // namespace rocks
