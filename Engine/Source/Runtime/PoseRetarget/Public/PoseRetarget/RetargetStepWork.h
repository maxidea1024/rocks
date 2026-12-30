#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetDrivenSettings.h>

namespace rocks {

// step이 캐릭터마다 갖는 작업 메모리와 기억이다. 필요한 step만 자기 종류를 만든다.
class RetargetStepWork {
public:
    RetargetStepWork() noexcept = default;
    RetargetStepWork(const RetargetStepWork&) = delete;
    RetargetStepWork& operator=(const RetargetStepWork&) = delete;
    virtual ~RetargetStepWork() noexcept = default;

    // 앞 프레임에서 기억한 것을 지운다. 순간 이동하거나 클립을 처음부터 다시 틀 때와, step이
    // LOD로 쉬거나 이은 값이 꺼 둔 프레임마다 부른다.
    virtual void Forget() noexcept {
    }

    // 이어진 칸이 있는 step의 이번 프레임 설정이다. 없으면 nullptr이고, step은 자기 설정을 쓴다.
    const RetargetDrivenSettings* DrivenSettings() const noexcept {
        return driven_.Get();
    }

    RetargetDrivenSettings* DrivenSettings() noexcept {
        return driven_.Get();
    }

    // 실행기가 step의 CreateDrivenSettings로 만든 것을 준다.
    void SetDrivenSettings(UniquePtr<RetargetDrivenSettings> driven) noexcept {
        driven_ = Move(driven);
    }

private:
    UniquePtr<RetargetDrivenSettings> driven_;
};

} // namespace rocks
