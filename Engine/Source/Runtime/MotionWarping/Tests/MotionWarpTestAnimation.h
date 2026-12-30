#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Text/Name.h>
#include <MotionWarping/MotionWarpAnimation.h>

namespace rocks::motion_warp_test {

// 키 사이를 곧게 잇는 root 트랙이다. 위치와 방향은 메시 컴포넌트의 공간이고 첫 키부터 시간의
// 차례다.
class TestAnimation final : public MotionWarpAnimation {
public:
    static constexpr uint32 MaxKeys = 12;

    void Add(float time, const Vec3d& position, const Rotator<double>& rotation = {}) noexcept;

    Transform3f ExtractMotion(float begin, float end) const noexcept override;
    Transform3f RootTransform(float time) const noexcept override;
    Optional<Transform3f> BoneTransform(Name bone, float time) const noexcept override;

    float MotionEnd() const noexcept override {
        return motionEnd;
    }

    // hand라는 본의, root에서 본 변환이다.
    Name hand;
    Transform3d handFromRoot = Transform3d::Identity();
    float motionEnd = 1.0f;

private:
    Transform3d RootAt(double time) const noexcept;

    double times_[MaxKeys] = {};
    Vec3d positions_[MaxKeys];
    Quatd rotations_[MaxKeys];
    uint32 count_ = 0;
};

} // namespace rocks::motion_warp_test
