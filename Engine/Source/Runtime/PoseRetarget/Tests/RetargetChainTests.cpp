#include "RetargetTestSkeleton.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IkRig/IkHierarchy.h>
#include <PoseRetarget/RetargetChain.h>
#include <TestSupport/Test.h>

// 사슬의 비율과, 비율로 다른 사슬의 곳을 찾는 규칙이다(Docs/Design/PoseRetarget 2.3절).
namespace rocks::retarget_chain_tests_file {

namespace {

using namespace rocks::retarget_test;

// 바닥에서 위로 뻗은 뼈대와, 그 전체를 잇는 사슬이다. lengths는 본 사이의 길이다.
struct Line {
    explicit Line(std::initializer_list<float> lengths) noexcept
        : names(allocator), skeleton(names, allocator), hierarchy(allocator), chain(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        (void)skeleton.Add("root", -1, Vec3::Zero());
        uint32 last = skeleton.Add("bone", 0, Vec3(0, 0, 10));
        for (const float length : lengths) {
            last = skeleton.Add("bone", static_cast<int32>(last), Vec3(0, 0, length));
        }

        ready = ready && skeleton.ready && hierarchy.Build(skeleton.Input()).IsOk() &&
                chain.Build(hierarchy, IkRigChain{}, 1, last).IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    TestSkeleton skeleton;
    IkHierarchy hierarchy;
    RetargetChain chain;
    bool ready = false;
};

bool Near(double left, double right) noexcept {
    return math::Abs(left - right) < 1.0e-6;
}

} // namespace

TEST(RetargetChain_MeasuresRatios) {
    const Line line({10.0f, 30.0f, 60.0f});
    REQUIRE(line.ready);
    const Span<const double> ratios = line.chain.Ratios();
    REQUIRE(ratios.Size() == 4);
    CHECK(ratios[0] == 0.0);
    CHECK(Near(ratios[1], 0.1));
    CHECK(Near(ratios[2], 0.4));
    CHECK(ratios[3] == 1.0);
    CHECK(Near(line.chain.Length(), 100.0));
    CHECK(line.chain.ParentBone() == 0);
    CHECK(line.chain.Bones()[0] == 1);
    CHECK(line.chain.Bones()[3] == 4);
}

TEST(RetargetChain_SingleBoneIsTheEnd) {
    const Line line({});
    REQUIRE(line.ready);
    REQUIRE(line.chain.Ratios().Size() == 1);
    CHECK(line.chain.Ratios()[0] == 1.0);
    CHECK(line.chain.Length() == 0.0);
    for (const double ratio : {0.0, 0.5, 1.0}) {
        CHECK(line.chain.PointAt(ratio).link == 0);
        CHECK(line.chain.PointAt(ratio).alpha == 0.0);
    }
}

// 길이가 없는 사슬은 고르게 나눈다.
TEST(RetargetChain_SplitsAChainWithoutLength) {
    const Line line({0.0f, 0.0f, 0.0f, 0.0f});
    REQUIRE(line.ready);
    for (usize link = 0; link < 5; ++link) {
        CHECK(Near(line.chain.Ratios()[link], 0.25 * static_cast<double>(link)));
    }
}

TEST(RetargetChain_FindsThePoint) {
    const Line line({10.0f, 30.0f, 60.0f});
    REQUIRE(line.ready);
    const struct {
        double ratio;
        uint32 link;
        double alpha;
        uint32 nearest;
    } cases[] = {
        {0.0, 0, 0.0, 0},         {0.05e-3, 0, 0.0, 0},   {0.05, 0, 0.5, 0},
        {0.2, 1, 1.0 / 3.0, 1},   {0.3, 1, 2.0 / 3.0, 2}, {0.7, 2, 0.5, 2},
        {0.71, 2, 0.31 / 0.6, 3}, {0.99995, 3, 0.0, 3},   {1.0, 3, 0.0, 3},
    };
    for (const auto& one : cases) {
        const RetargetChainPoint point = line.chain.PointAt(one.ratio);
        CHECK(point.link == one.link);
        CHECK(Near(point.alpha, one.alpha));
        // 0.05와 0.7은 두 본의 가운데라 반올림에 따라 갈린다.
        if (one.alpha != 0.5) {
            CHECK(line.chain.NearestLink(one.ratio) == one.nearest);
        }
    }
}

// 비율이 모두 같으면 섞지 않고 같은 번째 본을 본다. 길이가 0인 뼈가 있어도 그렇다.
TEST(RetargetChain_SameRatiosUseTheSameLink) {
    const Line small({10.0f, 0.0f, 10.0f});
    const Line large({25.0f, 0.0f, 25.0f});
    const Line other({10.0f, 0.0f, 12.0f});
    const Line longer({10.0f, 0.0f, 5.0f, 5.0f});
    REQUIRE(small.ready);
    REQUIRE(large.ready);
    REQUIRE(other.ready);
    REQUIRE(longer.ready);
    for (uint32 link = 0; link < 4; ++link) {
        CHECK(small.chain.PointIn(large.chain, link).link == link);
        CHECK(small.chain.PointIn(large.chain, link).alpha == 0.0);
        CHECK(small.chain.NearestIn(large.chain, link) == link);
    }

    // 하나라도 다르면 비율로 찾는다. 비율이 같은 본 가운데 PointAt은 뒤의 것, NearestLink는 앞의
    // 것이다.
    CHECK(small.chain.PointIn(other.chain, 1).link == 2);
    CHECK(small.chain.PointIn(other.chain, 1).alpha > 0.0);
    CHECK(small.chain.NearestIn(other.chain, 2) == 1);
    CHECK(small.chain.PointIn(longer.chain, 1).link == 2);
    CHECK(small.chain.PointIn(longer.chain, 1).alpha == 0.0);

    // 앞의 비율이 모두 같아도 본 수가 다르면 비율로 찾는다.
    const Line two({10.0f});
    const Line twist({10.0f, 0.0f});
    REQUIRE(two.ready);
    REQUIRE(twist.ready);
    CHECK(two.chain.PointIn(twist.chain, 1).link == 2);
}

TEST(RetargetChain_KeepsTheNames) {
    Line line({10.0f});
    REQUIRE(line.ready);
    auto name = line.names.TryIntern("arm");
    auto goal = line.names.TryIntern("hand_goal");
    REQUIRE(name.IsOk());
    REQUIRE(goal.IsOk());
    IkRigChain chain;
    chain.name = name.Value();
    chain.goal = goal.Value();
    RetargetChain made(line.allocator);
    REQUIRE(made.Build(line.hierarchy, chain, 1, 2));
    CHECK(made.ChainName() == name.Value());
    CHECK(made.Goal() == goal.Value());
}

TEST(RetargetChain_SamplesTheShortWay) {
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 1.0);
    const Transform3d transforms[] = {
        Transform3d(Quatd::Identity(), Vec3d(0, 0, 0), Vec3d(2, 2, 2)),
        // 부호만 뒤집은 같은 회전이다.
        Transform3d(Quatd(-turn.x, -turn.y, -turn.z, -turn.w), Vec3d(10, 0, 0), Vec3d(3, 3, 3)),
    };
    const Transform3d middle = RetargetChainPoint{0, 0.5}.Sample(transforms);
    CHECK(Near(middle.translation.x, 5.0));
    CHECK(AngularDistance(middle.rotation, Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 0.5)) < 1.0e-6);
    CHECK(middle.scale == Vec3d::One());
    CHECK(RetargetChainPoint({1, 0.0}).Sample(transforms).scale == Vec3d::One());
    CHECK(RetargetChainPoint({1, 0.0}).Sample(transforms).translation == Vec3d(10, 0, 0));
}

} // namespace rocks::retarget_chain_tests_file
