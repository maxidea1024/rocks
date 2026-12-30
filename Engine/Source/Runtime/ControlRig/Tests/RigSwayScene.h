#pragma once

#include "RigTailScene.h"

namespace rocks::rig_test {

inline constexpr double StepSeconds = 1.0 / 60.0;

// 몸이 움직이는 동안 꼬리를 프레임마다 쉬는 자세로 되돌리고 노드를 돌린다.
struct SwayScene : TailScene {
    SwayScene(StringView key, Span<const Transform3d> restLocals,
              const RigNodeSettings& settings = {}) noexcept
        : TailScene(key, restLocals, settings), home(Global(body)) {
        for (uint32 link = 0; link < count; ++link) {
            locals[link] = restLocals[link];
        }
    }

    // 몸을 place에 놓고 한 프레임을 돌린다. before는 노드가 쓰기 전의 자세다.
    RigExecuteResult Frame(double seconds, const Transform3d& place) noexcept {
        CHECK(hierarchy.SetTransform(body, place, RigSpace::Global));
        for (uint32 link = 0; link < count; ++link) {
            CHECK(hierarchy.SetTransform(links[link], locals[link], RigSpace::Local));
        }

        for (uint32 link = 0; link < count; ++link) {
            before[link] = Global(links[link]);
        }

        input.deltaSeconds = seconds;
        return Run();
    }

    void MustFrame(double seconds, const Transform3d& place) noexcept {
        const RigExecuteResult result = Frame(seconds, place);
        CHECK(result.isComplete && result.failureCount == 0);
    }

    // 몸이 처음 자리에 가만히 있는 프레임이다.
    void Rest(double seconds) noexcept {
        MustFrame(seconds, home);
    }

    // 자세가 가장 많이 다른 만큼이다.
    double GapTo(SwayScene& other) noexcept {
        double gap = 0.0;
        for (uint32 link = 0; link < count; ++link) {
            gap = math::Max(gap, GapOf(Link(link), other.Link(link)));
        }

        return gap;
    }

    double GapToRest() noexcept {
        double gap = 0.0;
        for (uint32 link = 0; link < count; ++link) {
            gap = math::Max(gap, GapOf(Link(link), before[link]));
        }

        return gap;
    }

    Transform3d home;
    Transform3d locals[MaxLinks];
};

// 옆으로 오가며 고개를 돌리는 몸이다.
inline Transform3d SwayingBody(double seconds) noexcept {
    Transform3d place =
        Turned(8.0 * math::Sin(seconds * 3.0), 25.0 * math::Sin(seconds * 5.0), 0.0);
    place.translation = Vec3d(10.0 * seconds, 15.0 * math::Sin(seconds * 6.0), 90.0);
    return place;
}

// 첫 실행 뒤 1초를 돌린다. framesPerSecond가 0이면 길이가 제각각인 프레임이다. motion(시각)은 몸의
// 자리다.
template <typename Motion>
void PlayOneSecond(SwayScene& scene, uint32 framesPerSecond, Motion motion) noexcept {
    scene.MustFrame(0.0, motion(0.0));
    if (framesPerSecond != 0) {
        for (uint32 frame = 1; frame <= framesPerSecond; ++frame) {
            scene.MustFrame(1.0 / framesPerSecond,
                            motion(static_cast<double>(frame) / framesPerSecond));
        }

        return;
    }

    SpatialRandom random(77);
    double now = 0.0;
    while (now < 1.0) {
        const double seconds = math::Min(random.Between(0.001, 0.04), 1.0 - now);
        now = 1.0 - now <= seconds ? 1.0 : now + seconds;
        scene.MustFrame(seconds, motion(now));
    }
}

} // namespace rocks::rig_test
