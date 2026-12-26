#pragma once

#include "MotionWarpTestAnimation.h"

#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <MotionWarping/MotionWarpEvaluation.h>
#include <TestSupport/Test.h>

namespace rocks::motion_warp_test {

// 구간에 일어난 일 하나다.
struct WindowEvent {
    uint32 step = 0;
    bool began = false;
    MotionWarpWindowEnd reason = MotionWarpWindowEnd::Reached;
};

class EventRecorder final : public MotionWarpObserver {
public:
    static constexpr uint32 MaxEvents = 32;

    void OnWindowBegan(uint32 step) noexcept override {
        Add({step, true});
    }

    void OnWindowEnded(uint32 step, MotionWarpWindowEnd reason) noexcept override {
        Add({step, false, reason});
    }

    void OnPointBoneMissing(uint32) noexcept override {
        ++missingBones;
    }

    // 다음 알림이 step의 시작인지, 또는 reason으로 끝난 것인지 보고 넘어간다.
    bool Began(uint32 step) noexcept;
    bool Ended(uint32 step, MotionWarpWindowEnd reason) noexcept;

    // 남은 알림이 없는지다.
    bool IsDone() const noexcept {
        return read_ == count_;
    }

    uint32 missingBones = 0;

private:
    void Add(const WindowEvent& event) noexcept;

    WindowEvent events_[MaxEvents];
    uint32 count_ = 0;
    uint32 read_ = 0;
};

// 캐릭터 하나다. 메시가 Actor에 붙어 있고, 막히는 것 없이 root motion만큼 움직인다.
class Scene {
public:
    static constexpr uint32 MaxSteps = 4;

    Scene() noexcept;

    // 구간을 더한다. 설정은 부른 쪽이 갖는다.
    MotionWarpStep& AddWindow(float start, float end, const MotionWarpEventSettings& settings,
                              const Vec3d& location, const Quatd& rotation = {}) noexcept;
    MotionWarpStep& AddScale(float start, float end,
                             const RootMotionScaleEventSettings& settings) noexcept;

    // Actor에서 본 메시의 자리와 scale을 정한다. 지금 Actor의 자리를 기준으로 한다.
    void PlaceMesh(const Vec3d& offset, const Quatd& rotation,
                   const Vec3d& scale = Vec3d(1.0, 1.0, 1.0)) noexcept;

    // begin에서 end로 재생하고 움직인다. 고친 움직임을 돌려준다.
    Transform3f Play(float begin, float end) noexcept;
    Transform3f PlayRanges(Span<const AnimationCompositionRange> ranges) noexcept;
    // begin에서 end까지를 count번에 나눠 재생한다.
    void PlayInFrames(float begin, float end, uint32 count) noexcept;

    Span<MotionWarpStep> Steps() noexcept {
        return Span<MotionWarpStep>(steps_, count_);
    }

    Vec3d ActorLocation() const noexcept {
        return actor.ToTransform3d().translation;
    }

    Quatd ActorRotation() const noexcept {
        return actor.ToTransform3d().rotation;
    }

    Vec3d MeshLocation() const noexcept {
        return component.ToTransform3d().translation;
    }

    TestAnimation animation;
    Transform actor;
    Transform component;
    Vec3d up = Vec3d(0.0, 0.0, 1.0);
    double translationScale = 1.0;
    EventRecorder events;

private:
    void Move(const Transform3f& motion) noexcept;

    MotionWarpStep steps_[MaxSteps];
    uint32 count_ = 0;
};

// 두 방향 사이의 각(도)이다.
double DegreesBetween(const Quatd& left, const Quatd& right) noexcept;
Quatd Yaw(double degrees) noexcept;

} // namespace rocks::motion_warp_test
