#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/ToeLift.h"
#include "RetargetUeGround.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/Test.h>

// 발가락을 굽히는 각이다(Docs/Design/PoseRetarget 4.2절).
namespace rocks::retarget_toe_lift_tests_file {

using namespace rocks::retarget_test;

namespace {

// 축 둘레로 돌 때 끝이 가장 높이 올라가는 높이를 발가락의 길이로 나눈 것이다.
double RiseOf(const Vec3d& toe, const Vec3d& axis) noexcept {
    const double across = (toe - axis * Dot(toe, axis)).Length();
    return across * math::Sqrt(math::Max(1.0 - axis.z * axis.z, 0.0)) / toe.Length();
}

} // namespace

// 축이 서 갈수록 덜 굽힌다. 그 밖에는 UE와 같다.
TEST(RetargetToeLift_MatchesUe) {
    RandomStream random(1300);
    uint32 bent = 0;
    uint32 faded = 0;
    uint32 left = 0;
    for (uint32 round = 0; round < 2000; ++round) {
        const Vec3d start = ik_test::RandomVector(random, 10.0);
        const Vec3d end = start + ik_test::RandomVector(random, 10.0);
        // 넷에 하나는 축이 거의 서 있다.
        const Vec3d stands = round % 4 == 0 ? Vec3d(0.1, 0.1, 1.0) : Vec3d::One();
        const Vec3d axis =
            (ik_test::RandomVector(random, 1.0) * stands).NormalizedOr(Vec3d::UnitX());
        const double angle = floor_math::ToeLiftAngle(start, end, axis);
        const double rise = RiseOf(end - start, axis);
        const double weight = math::Clamp((rise - 0.05) / 0.15, 0.0, 1.0);
        const double wanted = ToeAngleLikeUe(start, end, axis);
        CHECK(math::Abs(angle - wanted * weight) < 1.0e-9);
        CHECK(angle >= 0.0);
        if (wanted > 0.0) {
            bent += weight == 1.0 ? 1 : 0;
            faded += weight > 0.0 && weight < 1.0 ? 1 : 0;
            left += weight == 0.0 ? 1 : 0;
        }
    }

    CHECK(bent > 200);
    CHECK(faded > 20);
    CHECK(left > 5);
}

// 길이가 없는 발가락은 굽히지 않는다.
TEST(RetargetToeLift_LeavesAnEmptyToe) {
    const Vec3d start(3, 4, -5);
    CHECK(floor_math::ToeLiftAngle(start, start, Vec3d::UnitY()) == 0.0);
    // 두 방향 가운데 하나는 위로 굽는 쪽이다.
    for (const double reach : {1.0e-4, -1.0e-4}) {
        CHECK(floor_math::ToeLiftAngle(start, start + Vec3d(reach, 0, 0), Vec3d::UnitY()) == 0.0);
    }
}

// 끝이 바닥에 꼭 놓였는데 반올림으로 조금 아래에 있어도, 발가락이 뒤집히지 않는다.
TEST(RetargetToeLift_KeepsAToeThatTouchesTheFloor) {
    RandomStream random(1301);
    uint32 flipped = 0;
    for (uint32 round = 0; round < 20000; ++round) {
        const double height = 0.5 + 8.0 * random.NextDouble01();
        const Vec3d start(50.0 * random.NextDouble01(), 30.0, height);
        // 축에서 볼 때 끝이 내려가는 쪽과 올라가는 쪽을 모두 본다.
        const double reach = -9.0 + 18.0 * random.NextDouble01();
        const Vec3d end(start.x + reach, 30.0, -1.0e-15 * random.NextDouble01());
        const Vec3d axis = Vec3d::UnitY();
        CHECK(floor_math::ToeLiftAngle(start, end, axis) == 0.0);
        flipped += ToeAngleLikeUe(start, end, axis) > 0.1 ? 1 : 0;
    }

    // UE의 식은 뒤집힌다. 이 시험이 그 자리를 지나는지 확인한다.
    CHECK(flipped > 100);
}

} // namespace rocks::retarget_toe_lift_tests_file
