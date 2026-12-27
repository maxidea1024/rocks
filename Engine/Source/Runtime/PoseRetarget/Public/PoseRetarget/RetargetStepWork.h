#pragma once

namespace rocks {

// step이 캐릭터마다 갖는 작업 메모리와 기억이다. 필요한 step만 자기 종류를 만든다.
class RetargetStepWork {
public:
    RetargetStepWork() noexcept = default;
    RetargetStepWork(const RetargetStepWork&) = delete;
    RetargetStepWork& operator=(const RetargetStepWork&) = delete;
    virtual ~RetargetStepWork() noexcept = default;

    // 앞 프레임에서 기억한 것을 지운다. 순간 이동하거나 클립을 처음부터 다시 틀 때와, step이
    // LOD로 쉬는 프레임마다 부른다.
    virtual void Forget() noexcept {
    }
};

} // namespace rocks
