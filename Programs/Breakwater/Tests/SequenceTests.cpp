#include "../Private/CameraRig.h"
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
