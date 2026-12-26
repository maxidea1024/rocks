#include "MotionWarpTestScene.h"

#include <Core/Math/MathUtility.h>

namespace rocks::motion_warp_test {

void EventRecorder::Add(const WindowEvent& event) noexcept {
    REQUIRE(count_ < MaxEvents);
    events_[count_++] = event;
}

bool EventRecorder::Began(uint32 step) noexcept {
    if (read_ == count_) {
        return false;
    }

    const WindowEvent& event = events_[read_++];
    return event.began && event.step == step;
}

bool EventRecorder::Ended(uint32 step, MotionWarpWindowEnd reason) noexcept {
    if (read_ == count_) {
        return false;
    }

    const WindowEvent& event = events_[read_++];
    return !event.began && event.step == step && event.reason == reason;
}

Scene::Scene() noexcept : actor(Quatd::Identity(), Vec3d(), Vec3d::One()), component(actor) {
}

MotionWarpStep& Scene::AddWindow(float start, float end, const MotionWarpEventSettings& settings,
                                 const Vec3d& location, const Quatd& rotation) noexcept {
    CHECK(count_ < MaxSteps);
    MotionWarpStep& step = steps_[count_++];
    step.window.start = start;
    step.window.end = end;
    step.window.warp = &settings;
    step.target.exists = true;
    step.target.location = location;
    step.target.rotation = rotation;
    return step;
}

MotionWarpStep& Scene::AddScale(float start, float end,
                                const RootMotionScaleEventSettings& settings) noexcept {
    CHECK(count_ < MaxSteps);
    MotionWarpStep& step = steps_[count_++];
    step.window.start = start;
    step.window.end = end;
    step.window.scale = &settings;
    return step;
}

void Scene::PlaceMesh(const Vec3d& offset, const Quatd& rotation, const Vec3d& scale) noexcept {
    component = Transform(ActorRotation() * rotation,
                          ActorLocation() + ActorRotation().RotateVector(offset), scale);
}

void Scene::Move(const Transform3f& motion) noexcept {
    // 이동 컴포넌트와 같다(World의 ConvertRootMotionToWorld): 메시가 움직인 만큼 Actor가 함께 간다.
    const Transform3d mesh = component.ToTransform3d();
    const Vec3d offset = mesh.rotation.UnrotateVector(ActorLocation() - mesh.translation);
    const Quatd actorFromMesh = mesh.rotation.Conjugate() * ActorRotation();
    const auto turned = (mesh.rotation * Quatd(motion.rotation)).TryNormalize();
    REQUIRE(turned);
    const Quatd rotation = turned.Value();
    const Vec3d location =
        mesh.translation + mesh.rotation.RotateVector(mesh.scale * Vec3d(motion.translation));
    component = Transform(rotation, location, mesh.scale);
    actor =
        Transform(rotation * actorFromMesh, location + rotation.RotateVector(offset), Vec3d::One());
}

Transform3f Scene::PlayRanges(Span<const AnimationCompositionRange> ranges) noexcept {
    MotionWarpInput input{animation, ranges, component, actor, up, translationScale};
    const Transform3f motion = WarpRootMotion(input, Steps(), events);
    Move(motion);
    return motion;
}

Transform3f Scene::Play(float begin, float end) noexcept {
    AnimationCompositionRange range;
    range.begin = begin;
    range.end = end;
    return PlayRanges(Span<const AnimationCompositionRange>(&range, 1));
}

void Scene::PlayInFrames(float begin, float end, uint32 count) noexcept {
    float time = begin;
    for (uint32 frame = 1; frame <= count; ++frame) {
        const float next = frame == count ? end
                                          : begin + (end - begin) * static_cast<float>(frame) /
                                                        static_cast<float>(count);
        (void)Play(time, next);
        time = next;
    }
}

double DegreesBetween(const Quatd& left, const Quatd& right) noexcept {
    return math::RadiansToDegrees(AngularDistance(left, right));
}

Quatd Yaw(double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(degrees));
}

} // namespace rocks::motion_warp_test
