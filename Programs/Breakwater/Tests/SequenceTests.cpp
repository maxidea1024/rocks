#include "../Private/Sequence.h"

#include <cassert>
#include <cmath>

int main() {
    using namespace breakwater;
    assert(ApertureAt(-1) == 0 && ApertureAt(63) == 0.5 && ApertureAt(100) == 1);
    assert(CameraAt(-1).forward == CameraAt(0).forward);
    assert(CameraAt(200).forward == CameraAt(Duration).forward);
    const Shot fixed = CameraAt(Hall);
    Shot previous = CameraAt(0);
    double opened = 0;
    for (int i = 0; i <= 10800; ++i) {
        const double time = i / 120.0;
        const Shot shot = CameraAt(time);
        assert(shot.height >= 160 && shot.fov >= 70 && shot.fov < 100);
        assert(std::abs(shot.yaw - previous.yaw) < 0.75);
        assert(std::abs(shot.forward - previous.forward) < 5);
        if (std::abs(shot.forward) < 120) {
            assert(std::abs(shot.right - 1350) < 150 && shot.height < 400);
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
