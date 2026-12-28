#include "IkTestRig.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/TwoBoneIk.h>
#include <TestSupport/Test.h>

// 두 마디를 바로 푸는 식을 시험한다(Docs/Design/ControlRig 13.6절).
namespace rocks {

namespace {

using ik_test::NearPoint;
using ik_test::RandomRotation;
using ik_test::RandomVector;

constexpr double Tight = 1.0e-9;

// 위 30, 아래 20인 팔이 X로 곧게 뻗어 있다.
TwoBoneIkInput StraightTwoBones(const Vec3d& goal) noexcept {
    TwoBoneIkInput input;
    input.root = Vec3d(100.0, 50.0, 10.0);
    input.joint = input.root + Vec3d(30.0, 0.0, 0.0);
    input.end = input.root + Vec3d(50.0, 0.0, 0.0);
    input.goal = input.root + goal;
    input.upperLength = 30.0;
    input.lowerLength = 20.0;
    return input;
}

} // namespace

// 길이를 지키고, 닿으면 끝이 목표에 있고, 관절은 굽을 쪽에 있다. 이 셋이 답을 하나로 정한다.
TEST(TwoBoneIk_ReachesTowardTheBend) {
    RandomStream random(11);
    int32 reached = 0;
    for (int32 round = 0; round < 2000; ++round) {
        TwoBoneIkInput input;
        input.root = RandomVector(random, 1000.0);
        input.joint = input.root + RandomVector(random, 30.0);
        input.end = input.joint + RandomVector(random, 30.0);
        input.goal = input.root + RandomVector(random, 40.0);
        input.bend = RandomVector(random, 500.0);
        input.rootRotation = RandomRotation(random);
        input.upperLength = Distance(input.root, input.joint);
        input.lowerLength = Distance(input.joint, input.end);
        TwoBoneIkResult result;
        REQUIRE(SolveTwoBoneIk(input, result));
        CHECK(math::Abs(Distance(input.root, result.joint) - input.upperLength) < Tight);
        CHECK(math::Abs(Distance(result.joint, result.end) - input.lowerLength) < Tight);
        const double distance = Distance(input.goal, input.root);
        const double nearest = math::Abs(input.upperLength - input.lowerLength);
        const double farthest = input.upperLength + input.lowerLength;
        const double missed = Distance(result.end, input.goal);
        CHECK(math::Abs(missed - math::Max(distance - farthest,
                                           math::Max(nearest - distance, 0.0))) < Tight);
        reached += missed < Tight ? 1 : 0;
        const Vec3d line = (input.goal - input.root).NormalizedOr(Vec3d::Zero());
        CHECK(math::Abs(Dot(result.bend, line)) < Tight);
        CHECK(math::Abs(result.bend.Length() - 1.0) < Tight);
        CHECK(Dot(result.bend, input.bend) > 0.0);
        // 관절은 선과 굽은 쪽이 만드는 면 위에 있고 굽은 쪽에 있다.
        const Vec3d joint = result.joint - input.root;
        CHECK(math::Abs(Dot(joint, Cross(line, result.bend))) < Tight);
        CHECK(Dot(joint, result.bend) > -Tight);
    }

    CHECK(reached > 500);
}

// 굽을 쪽을 주지 않거나 선과 나란하면 관절이 있던 쪽, 그것도 없으면 뿌리 본의 축으로 정한 쪽이다.
TEST(TwoBoneIk_ChoosesTheBend) {
    TwoBoneIkInput input = StraightTwoBones(Vec3d(40.0, 0.0, 0.0));
    input.joint += Vec3d(0.0, 3.0, 0.0);
    TwoBoneIkResult result;
    for (const Vec3d& bend : {Vec3d(), Vec3d(5.0, 0.0, 0.0), Vec3d(-1.0, 0.0, 0.0)}) {
        input.bend = bend;
        REQUIRE(SolveTwoBoneIk(input, result));
        CHECK(NearPoint(result.bend, Vec3d(0.0, 1.0, 0.0), Tight));
        CHECK(result.joint.y > input.root.y + 1.0);
        CHECK(NearPoint(result.end, input.goal, Tight));
    }

    // 길이는 상관없다.
    for (const double length : {1.0, 1.0e6}) {
        input.bend = Vec3d(3.0, 0.0, -1.0) * length;
        REQUIRE(SolveTwoBoneIk(input, result));
        CHECK(NearPoint(result.bend, Vec3d(0.0, 0.0, -1.0), Tight));
    }

    input = StraightTwoBones(Vec3d(40.0, 0.0, 0.0));
    REQUIRE(SolveTwoBoneIk(input, result));
    const Vec3d first = result.bend;
    CHECK(math::Abs(first.Length() - 1.0) < Tight && math::Abs(first.x) < Tight);
    // 0.01cm보다 가까운 흔들림에는 뒤집히지 않는다.
    for (const double shake : {0.009, -0.009}) {
        input.joint = input.root + Vec3d(30.0, 0.0, 0.0) + first * shake;
        REQUIRE(SolveTwoBoneIk(input, result));
        CHECK(NearPoint(result.bend, first, Tight));
    }

    // 뿌리 본을 돌리면 굽을 쪽도 따라 돈다.
    input.joint = input.root + Vec3d(30.0, 0.0, 0.0);
    input.rootRotation = Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), 1.0);
    REQUIRE(SolveTwoBoneIk(input, result));
    CHECK(NearPoint(result.bend, input.rootRotation.RotateVector(first), Tight));
}

TEST(TwoBoneIk_StopsAtTheEndsOfItsReach) {
    TwoBoneIkInput input = StraightTwoBones(Vec3d(0.0, 0.0, 80.0));
    TwoBoneIkResult result;
    REQUIRE(SolveTwoBoneIk(input, result));
    CHECK(NearPoint(result.joint, input.root + Vec3d(0.0, 0.0, 30.0), Tight));
    CHECK(NearPoint(result.end, input.root + Vec3d(0.0, 0.0, 50.0), Tight));

    // 10보다 가까이 접을 수 없다.
    input.goal = input.root + Vec3d(0.0, 0.0, 4.0);
    REQUIRE(SolveTwoBoneIk(input, result));
    CHECK(NearPoint(result.end, input.root + Vec3d(0.0, 0.0, 10.0), Tight));

    // 목표가 뿌리에 있으면 끝이 있던 쪽으로 접는다. 뿌리와 끝도 겹치면 관절이 있던 쪽이다.
    input.goal = input.root;
    REQUIRE(SolveTwoBoneIk(input, result));
    CHECK(NearPoint(result.end, input.root + Vec3d(10.0, 0.0, 0.0), Tight));
    input.end = input.root;
    input.joint = input.root + Vec3d(0.0, 30.0, 0.0);
    REQUIRE(SolveTwoBoneIk(input, result));
    CHECK(NearPoint(result.end, input.root + Vec3d(0.0, 10.0, 0.0), Tight));
    // 모두 겹쳐 있어도 길이대로 놓는다.
    input.joint = input.root;
    REQUIRE(SolveTwoBoneIk(input, result));
    CHECK(math::Abs(Distance(result.joint, input.root) - 30.0) < Tight);
    CHECK(math::Abs(Distance(result.joint, result.end) - 20.0) < Tight);
}

TEST(TwoBoneIk_AcceptsMissingLengths) {
    TwoBoneIkInput input = StraightTwoBones(Vec3d(0.0, 15.0, 0.0));
    TwoBoneIkResult result;
    result.joint = Vec3d(1.0, 2.0, 3.0);
    input.upperLength = 0.0;
    input.lowerLength = 0.0;
    CHECK(!SolveTwoBoneIk(input, result));
    CHECK(result.joint == Vec3d(1.0, 2.0, 3.0));
    input.lowerLength = 20.0;
    REQUIRE(SolveTwoBoneIk(input, result));
    CHECK(NearPoint(result.joint, input.root, Tight));
    CHECK(NearPoint(result.end, input.root + Vec3d(0.0, 20.0, 0.0), Tight));
    input.upperLength = 30.0;
    input.lowerLength = 0.0;
    REQUIRE(SolveTwoBoneIk(input, result));
    CHECK(NearPoint(result.joint, input.root + Vec3d(0.0, 30.0, 0.0), Tight));
    CHECK(NearPoint(result.end, result.joint, Tight));
}

// 늘이기는 이어지고, 한도를 넘지 않고, 두 마디가 같은 비율로 는다.
TEST(TwoBoneIk_StretchesWithoutJumps) {
    double last = 0.0;
    for (double distance = 0.0; distance <= 100.0; distance += 0.25) {
        TwoBoneIkInput input = StraightTwoBones(Vec3d(0.0, distance, 0.0));
        input.bend = Vec3d(0.0, 0.0, 1.0);
        input.allowsStretch = true;
        TwoBoneIkResult result;
        REQUIRE(SolveTwoBoneIk(input, result));
        const double upper = Distance(result.joint, input.root);
        const double lower = Distance(result.joint, result.end);
        CHECK(math::Abs(upper / 30.0 - lower / 20.0) < Tight);
        const double ratio = distance / 50.0;
        const double wanted = 1.0 + 0.25 * math::Clamp((ratio - 0.75) / 0.5, 0.0, 1.0);
        CHECK(math::Abs(upper / 30.0 - wanted) < Tight);
        CHECK(upper >= last - Tight);
        last = upper;
        if (distance >= 10.0 && distance <= 62.5) {
            CHECK(NearPoint(result.end, input.goal, Tight));
        }
    }

    CHECK(math::Abs(last - 37.5) < Tight);
    // 시작이 끝보다 늦거나 끝이 1이면 늘이지 않는다.
    for (const Vec3d& range :
         {Vec3d(1.3, 1.2, 0.0), Vec3d(1.2, 1.2, 0.0), Vec3d(0.5, 1.0, 0.0), Vec3d(0.5, 0.8, 0.0)}) {
        TwoBoneIkInput input = StraightTwoBones(Vec3d(0.0, 200.0, 0.0));
        input.allowsStretch = true;
        input.stretchStart = range.x;
        input.maximumStretch = range.y;
        TwoBoneIkResult result;
        REQUIRE(SolveTwoBoneIk(input, result));
        CHECK(NearPoint(result.end, input.root + Vec3d(0.0, 50.0, 0.0), Tight));
    }
}

} // namespace rocks
