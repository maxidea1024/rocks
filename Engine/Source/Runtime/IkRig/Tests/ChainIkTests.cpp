#include "IkTestRig.h"
#include "IkUeChain.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/ChainIk.h>
#include <TestSupport/Test.h>

// 긴 사슬을 되풀이해 푸는 식을 시험한다(Docs/Design/ControlRig 13.7절).
namespace rocks {

namespace {

using ik_test::NearPoint;
using ik_test::RandomRotation;
using ik_test::RandomVector;

constexpr usize MaximumJoints = 12;

struct TestChain {
    // 무작위로 굽은 사슬이다.
    TestChain(RandomStream& random, usize jointCount) noexcept : count(jointCount) {
        joints[0] = RandomVector(random, 100.0);
        for (usize joint = 1; joint < count; ++joint) {
            joints[joint] = joints[joint - 1] + RandomVector(random, 12.0) + Vec3d(6.0, 0.0, 0.0);
        }

        Measure();
    }

    // X로 곧게 선 사슬이다. 마디의 길이는 10이다.
    explicit TestChain(usize jointCount) noexcept : count(jointCount) {
        for (usize joint = 0; joint < count; ++joint) {
            joints[joint] = Vec3d(10.0 * static_cast<double>(joint), 0.0, 0.0);
        }

        Measure();
    }

    void Measure() noexcept {
        total = 0.0;
        for (usize joint = 1; joint < count; ++joint) {
            lengths[joint] = Distance(joints[joint], joints[joint - 1]);
            total += lengths[joint];
        }
    }

    double Solve(const Vec3d& goal, const ChainIkOptions& options = {},
                 const Quatd& rotation = Quatd::Identity()) noexcept {
        const Vec3d root = joints[0];
        const double missed =
            SolveChainIk(Joints(), Lengths(), goal, rotation, options, Span<Vec3d>(work, count));
        CHECK(joints[0] == root);
        CHECK(math::Abs(missed - Distance(joints[count - 1], goal)) < 1.0e-12);
        return missed;
    }

    bool KeepsLengths() const noexcept {
        for (usize joint = 1; joint < count; ++joint) {
            if (math::Abs(Distance(joints[joint], joints[joint - 1]) - lengths[joint]) > 1.0e-9) {
                return false;
            }
        }

        return true;
    }

    Span<Vec3d> Joints() noexcept {
        return Span<Vec3d>(joints, count);
    }

    Span<const double> Lengths() const noexcept {
        return Span<const double>(lengths, count);
    }

    usize count = 0;
    double total = 0.0;
    Vec3d joints[MaximumJoints];
    double lengths[MaximumJoints] = {};
    Vec3d work[MaximumJoints];
};

} // namespace

TEST(ChainIk_MatchesUnreal) {
    RandomStream random(5);
    for (int32 round = 0; round < 600; ++round) {
        const usize count = 4 + static_cast<usize>(round % 7);
        TestChain chain(random, count);
        TestChain reference = chain;
        const Vec3d goal = chain.joints[0] + RandomVector(random, 1.0).NormalizedOr(Vec3d::Up()) *
                                                 (chain.total * (round % 5 == 0 ? 1.2 : 0.7));
        const double missed = chain.Solve(goal);
        ik_test::ReferenceSolveFabrik(reference.Joints(), reference.Lengths(), goal, 1.0, 10);
        CHECK(chain.KeepsLengths());
        for (usize joint = 0; joint < count; ++joint) {
            CHECK(NearPoint(chain.joints[joint], reference.joints[joint], 1.0e-6));
        }

        CHECK(round % 5 == 0 ? math::Abs(missed - chain.total * 0.2) < 1.0e-6 : missed < 5.0);
    }
}

// 관절이 둘과 셋이면 되풀이하지 않고 바로 닿는다.
TEST(ChainIk_SolvesShortChainsDirectly) {
    RandomStream random(6);
    ChainIkOptions options;
    options.maxIterations = 0;
    options.precision = 0.0;
    for (int32 round = 0; round < 300; ++round) {
        TestChain pair(random, 2);
        const Vec3d goal = pair.joints[0] + RandomVector(random, 40.0);
        const double wanted = math::Abs(Distance(goal, pair.joints[0]) - pair.lengths[1]);
        CHECK(math::Abs(pair.Solve(goal, options) - wanted) < 1.0e-9);
        CHECK(pair.KeepsLengths());

        TestChain three(random, 3);
        const Vec3d direction = RandomVector(random, 1.0).NormalizedOr(Vec3d::Up());
        const double nearest = math::Abs(three.lengths[1] - three.lengths[2]);
        const double distance = nearest + (three.total - nearest) * 0.5;
        CHECK(three.Solve(three.joints[0] + direction * distance, options) < 1.0e-9);
        CHECK(three.KeepsLengths());
    }
}

// 곧은 사슬도 굽는다. 목표가 선 위에 있든 조금 벗어났든 같은 모양이다.
TEST(ChainIk_BendsAStraightChain) {
    ChainIkOptions options;
    options.maxIterations = 40;
    options.precision = 0.01;
    TestChain first(6);
    CHECK(first.Solve(Vec3d(35.0, 0.0, 0.0), options) <= 0.01);
    CHECK(first.KeepsLengths());
    double deepest = 0.0;
    for (usize joint = 1; joint < first.count; ++joint) {
        deepest =
            math::Max(deepest, Vec3d(0.0, first.joints[joint].y, first.joints[joint].z).Length());
    }

    CHECK(deepest > 5.0);
    TestChain second(6);
    CHECK(second.Solve(Vec3d(35.0, 0.02, 0.0), options) <= 0.01);
    for (usize joint = 0; joint < first.count; ++joint) {
        CHECK(NearPoint(first.joints[joint], second.joints[joint], 1.0));
    }
}

// 닿는 거리의 경계를 지날 때 튀지 않고, 정밀도만큼 더 멀어지면 곧게 펴져 있다.
TEST(ChainIk_IsSteadyAtTheEndOfItsReach) {
    TestChain last(8);
    double reach = 0.0;
    for (double distance = 60.0; distance <= 80.0; distance += 0.02) {
        TestChain chain(8);
        for (usize joint = 1; joint + 1 < chain.count; ++joint) {
            chain.joints[joint].z = joint % 2 == 0 ? 3.0 : 6.0;
        }

        chain.Measure();
        reach = chain.total;
        const double missed = chain.Solve(Vec3d(0.0, distance, 0.0));
        CHECK(chain.KeepsLengths());
        for (usize joint = 0; distance > 60.0 && joint < chain.count; ++joint) {
            CHECK(NearPoint(chain.joints[joint], last.joints[joint], 0.5));
        }

        CHECK(distance < reach + 1.0 || math::Abs(missed - (distance - reach)) < 1.0e-9);
        last = chain;
    }

    CHECK(reach > 70.0 && reach < 78.0);
}

// 겹친 관절과 뿌리에 놓인 목표에도 유한한 답이 나온다.
TEST(ChainIk_SurvivesDegenerateChains) {
    for (usize count = 2; count <= 6; ++count) {
        TestChain chain(count);
        for (usize joint = 1; joint < count; joint += 2) {
            chain.joints[joint] = chain.joints[joint - 1];
        }

        chain.Measure();
        for (const Vec3d& goal : {Vec3d(), Vec3d(5.0, 0.0, 0.0), Vec3d(0.0, 0.0, 1000.0)}) {
            (void)chain.Solve(goal);
            CHECK(chain.KeepsLengths());
        }

        // 모두 한 점에 있어도 준 길이대로 편다.
        TestChain point(count);
        for (Vec3d& joint : point.Joints()) {
            joint = Vec3d(1.0, 2.0, 3.0);
        }

        (void)point.Solve(Vec3d(1.0, 2.0, 3.0) + Vec3d(0.0, 0.0, 500.0));
        CHECK(point.KeepsLengths());
        // 길이가 모두 0이면 그대로다.
        point = TestChain(count);
        for (Vec3d& joint : point.Joints()) {
            joint = Vec3d(1.0, 2.0, 3.0);
        }

        point.Measure();
        CHECK(point.Solve(Vec3d(9.0, 2.0, 3.0)) == 8.0);
        CHECK(point.joints[count - 1] == Vec3d(1.0, 2.0, 3.0));
    }
}

TEST(ChainIk_LeavesAChainThatIsCloseEnough) {
    TestChain chain(5);
    chain.lengths[2] = 25.0;
    const TestChain before = chain;
    CHECK(chain.Solve(Vec3d(40.0, 0.9, 0.0)) == 0.9);
    for (usize joint = 0; joint < chain.count; ++joint) {
        CHECK(chain.joints[joint] == before.joints[joint]);
    }
}

} // namespace rocks
