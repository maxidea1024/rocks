#include "../Private/CameraRig.h"
#include "../Private/DragonFlight.h"
#include "../Private/Sequence.h"

#include <cassert>
#include <math.h>

void CheckSequence() {
    using namespace breakwater;
    assert(ApertureAt(-1) == 0 && ApertureAt(63) == 0.5 && ApertureAt(100) == 1);
    assert(CameraAt(-1).forward == CameraAt(0).forward);
    assert(CameraAt(200).forward == CameraAt(Duration).forward);
    // 긴 마지막 프레임에도 처음으로 감기거나 컷을 발생시키면 안 된다.
    CameraRig rig;
    rig.Submitted();
    rig.Advance(Duration + 0.1);
    assert(!rig.Playing() && !rig.Cut() && rig.Aperture() == 1);
    const Shot end = CameraAt(Duration);
    assert(rig.View().yaw == end.yaw && rig.View().forward == end.forward);
    rig.Fly(0, 0, 0, 0, 0);
    assert(rig.View().yaw == end.yaw && rig.View().pitch == end.pitch);
    rig.Fly(10, 0, 0, 0, 100);
    rig.Advance(5);
    assert(rig.View().height == end.height + 100 && rig.Aperture() == 1);
    rig.Seek(Threshold);
    assert(rig.Cut() && rig.Aperture() == 0);
    rig.Fly(127, -4, 250, 30, 0);
    assert(rig.View().forward == CameraAt(Threshold).forward + 250);
    assert(rig.View().right == CameraAt(Threshold).right + 30);
    rig.Seek(Duration);
    assert(!rig.Playing() && rig.Cut() && rig.Aperture() == 1);
    assert(rig.View().yaw == end.yaw && rig.View().right == end.right);
    rig.Fly(0, 180, 0, 0, 0);
    assert(rig.View().pitch == 89);
    rig.Seek(0, true);
    rig.Fly(30, 50, 200, 100, 10);
    assert(rig.View().yaw == CameraAt(0).yaw && rig.View().height == CameraAt(0).height);
    assert(rig.Playing());

    // 한 바퀴 전체와 이음매에서 궤적, 자세, 추적 카메라에 컷이 없어야 한다.
    DragonPose last = DragonAt(0);
    bool river = false, summit = false, west = false, east = false;
    for (int tick = 1; tick <= DragonPeriod * 120; ++tick) {
        const DragonPose pose = DragonAt(tick / 120.0);
        const double travel = hypot(pose.forward - last.forward, pose.right - last.right);
        assert(travel > 2 && travel < 16);
        assert(fabs(pose.height - last.height) < 10);
        assert(fabs(remainder(pose.yaw - last.yaw, 360)) < 0.6);
        assert(fabs(pose.pitch - last.pitch) < 0.5 && fabs(pose.roll - last.roll) < 0.5);
        assert(fabs(remainder(pose.camera.yaw - last.camera.yaw, 360)) < 0.6);
        assert(fabs(pose.camera.pitch - last.camera.pitch) < 0.5);
        assert(hypot(pose.forward - pose.camera.forward, pose.right - pose.camera.right) > 2400);
        river |=
            fabs(pose.forward + 3700) < 300 && fabs(pose.right - 1100) < 1100 && pose.height < 3000;
        summit |= hypot(pose.forward - 1000, pose.right) < 1100 && pose.height > 6500;
        west |= pose.right < -7500;
        east |= pose.right > 7500;
        last = pose;
    }
    assert(river && summit && west && east);
    rig.TrackDragon();
    assert(rig.Tracking());
    rig.Citadel(0, true);
    assert(!rig.Tracking());
    const Shot start = rig.View();
    rig.Submitted();
    for (int i = 0; i < 108 * 120; ++i) {
        const Shot before = rig.View();
        rig.Advance(1.0 / 120);
        const Shot after = rig.View();
        assert(rig.Playing() && !rig.Cut());
        assert(fabs(remainder(after.yaw - before.yaw, 360.0)) < 0.5);
        assert(fabs(after.pitch - before.pitch) < 0.5);
        assert(fabs(after.forward - before.forward) < 6);
        assert(fabs(after.right - before.right) < 6);
        assert(fabs(after.height - before.height) < 4);

        // 16:9 화면 상단에 두 첨탑의 깃대가 잘리지 않을 여백이 있어야 한다.
        constexpr double Radians = 3.141592653589793 / 180;
        const double pitch = after.pitch * Radians;
        const double yaw = after.yaw * Radians;
        const auto checkSpire = [&](double x, double y, double z) {
            const double along =
                (100 * y - after.forward) * cos(yaw) + (100 * x - after.right) * sin(yaw);
            const double up = 100 * z - after.height;
            const double depth = along * cos(pitch) + up * sin(pitch);
            const double vertical = up * cos(pitch) - along * sin(pitch);
            assert(depth > 0);
            assert(fabs(vertical) < 0.98 * depth * tan(after.fov * Radians * 0.5) * 9 / 16);
        };
        checkSpire(-7.1, 14, 53.21);
        checkSpire(5.4, 15, 58.11);
    }
    assert(fabs(start.forward - rig.View().forward) < 0.001);
    assert(fabs(start.right - rig.View().right) < 0.001);
    rig.ToggleFlight();
    rig.Fly(0, 0, 0, 0, 100);
    assert(!rig.Playing() && fabs(rig.View().height - start.height - 100) < 0.001);
    rig.ToggleFlight();
    assert(rig.Playing() && rig.Cut() && fabs(rig.View().height - start.height) < 0.001);
    rig.Seek(0, true);
    rig.Advance(Duration);
    assert(!rig.Playing());

    const Shot fixed = CameraAt(Hall);
    Shot previous = CameraAt(0);
    double opened = 0;
    for (int i = 0; i <= 10800; ++i) {
        const double time = i / 120.0;
        const Shot shot = CameraAt(time);
        assert(shot.height >= 160 && shot.fov >= 70 && shot.fov < 100);
        assert(fabs(shot.yaw - previous.yaw) < 0.75);
        assert(fabs(shot.forward - previous.forward) < 5);
        if (fabs(shot.forward) < 120) {
            assert(fabs(shot.right - 1350) < 150 && shot.height < 400);
        }

        if (time >= Hall && time <= OpenHall) {
            assert(shot.forward == fixed.forward && shot.right == fixed.right);
            assert(shot.yaw == fixed.yaw && shot.pitch == fixed.pitch && shot.fov == fixed.fov);
        }

        const double next = ApertureAt(time);
        assert(next >= opened && next <= 1);
        opened = next;
        previous = shot;
    }
}
