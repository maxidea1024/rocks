#include "IkTestRig.h"
#include "IkUeChain.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <IkRig/CcdIk.h>
#include <TestSupport/Test.h>

// 관절을 하나씩 돌려 푸는 식을 시험한다(Docs/Design/ControlRig 13.7절).
namespace rocks {

namespace {

using ik_test::NearPoint;
using ik_test::NearRotation;
using ik_test::RandomRotation;
using ik_test::RandomVector;

constexpr usize MaximumJoints = 10;

struct CcdChain {
    CcdChain(RandomStream& random, usize jointCount) noexcept : count(jointCount) {
        joints[0].position = RandomVector(random, 100.0);
        for (usize joint = 0; joint < count; ++joint) {
            joints[joint].rotation = RandomRotation(random);
            if (joint != 0) {
                joints[joint].position =
                    joints[joint - 1].position + RandomVector(random, 12.0) + Vec3d(6.0, 0.0, 0.0);
            }
        }

        Remember();
    }

    // X로 곧게 선 사슬이다. 마디의 길이는 10이다.
    explicit CcdChain(usize jointCount) noexcept : count(jointCount) {
        for (usize joint = 0; joint < count; ++joint) {
            joints[joint].position = Vec3d(10.0 * static_cast<double>(joint), 0.0, 0.0);
        }

        Remember();
    }

    void Remember() noexcept {
        total = 0.0;
        for (usize joint = 0; joint < count; ++joint) {
            first[joint] = joints[joint];
            total += joint == 0 ? 0.0 : Distance(first[joint].position, first[joint - 1].position);
        }
    }

    double Solve(const Vec3d& goal, const CcdIkOptions& options = {},
                 Span<const double> limits = {}) noexcept {
        const double missed = SolveCcdIk(Joints(), goal, options, limits);
        CHECK(joints[0].position == first[0].position);
        CHECK(math::Abs(missed - Distance(joints[count - 1].position, goal)) < 1.0e-9);
        CHECK(IsRigid());
        return missed;
    }

    // 마디가 앞 관절의 회전에 붙어 있고, turned는 앞 관절을 기준으로 돈 각보다 작지 않다.
    bool IsRigid() const noexcept {
        Quatd above = Quatd::Identity();
        for (usize joint = 0; joint < count; ++joint) {
            const Quatd turn = joints[joint].rotation * first[joint].rotation.Conjugate();
            if (joint + 1 < count) {
                const Vec3d segment = first[joint + 1].position - first[joint].position;
                if (!NearPoint(joints[joint + 1].position,
                               joints[joint].position + turn.RotateVector(segment), 1.0e-8)) {
                    return false;
                }
            }

            if (AngularDistance(turn, above) > joints[joint].turned + 1.0e-7) {
                return false;
            }

            above = turn;
        }

        return true;
    }

    Span<CcdIkJoint> Joints() noexcept {
        return Span<CcdIkJoint>(joints, count);
    }

    usize count = 0;
    double total = 0.0;
    CcdIkJoint joints[MaximumJoints];
    CcdIkJoint first[MaximumJoints];
};

} // namespace

TEST(CcdIk_MatchesUnreal) {
    RandomStream random(9);
    for (int32 round = 0; round < 600; ++round) {
        const usize count = 3 + static_cast<usize>(round % 7);
        CcdChain chain(random, count);
        CcdChain reference = chain;
        CcdIkOptions options;
        options.startsFromTail = round % 2 == 0;
        options.stepLimit = round % 3 == 0 ? 0.1 : math::Pi<double> / 6.0;
        const Vec3d goal =
            chain.joints[0].position + RandomVector(random, 1.0).NormalizedOr(Vec3d::Up()) *
                                           (chain.total * (round % 5 == 0 ? 1.2 : 0.7));
        // 거의 곧은 사슬은 먼저 굽히므로 다르다.
        double widest = 0.0;
        const Vec3d line =
            (chain.joints[count - 1].position - chain.joints[0].position).NormalizedOr(Vec3d());
        for (usize joint = 1; joint < count; ++joint) {
            const Vec3d offset = chain.joints[joint].position - chain.joints[0].position;
            widest = math::Max(widest, (offset - ProjectOntoUnit(offset, line)).Length());
        }

        if (widest < chain.total * 0.011) {
            continue;
        }

        (void)chain.Solve(goal, options);
        ik_test::ReferenceSolveCcd(reference.Joints(), goal, options.precision,
                                   options.maxIterations, options.startsFromTail,
                                   options.stepLimit);
        for (usize joint = 0; joint < count; ++joint) {
            CHECK(
                NearPoint(chain.joints[joint].position, reference.joints[joint].position, 1.0e-4));
            CHECK(NearRotation(chain.joints[joint].rotation, reference.joints[joint].rotation,
                               1.0e-5));
        }
    }
}

// 돈 각을 모두 더한 것이 관절마다의 한도를 넘지 않는다. 0이면 그 관절은 돌지 않는다.
TEST(CcdIk_KeepsTheTurnLimits) {
    RandomStream random(10);
    for (int32 round = 0; round < 300; ++round) {
        const usize count = 3 + static_cast<usize>(round % 6);
        CcdChain chain(random, count);
        if (round % 4 == 0) {
            chain = CcdChain(count);
        }

        double limits[MaximumJoints] = {};
        for (usize joint = 0; joint < count; ++joint) {
            limits[joint] = joint % 3 == 1 ? 0.0 : random.NextDouble01() * 0.6;
        }

        CcdIkOptions options;
        options.startsFromTail = round % 2 == 0;
        options.maxIterations = 30;
        const Vec3d goal = chain.joints[0].position + RandomVector(random, chain.total * 0.6);
        const double before = Distance(goal, chain.joints[count - 1].position);
        const double missed = chain.Solve(goal, options, Span<const double>(limits, count));
        CHECK(missed <= before + 0.2 * chain.total * 0.01 + 1.0e-6 || round % 4 == 0);
        for (usize joint = 0; joint + 1 < count; ++joint) {
            CHECK(chain.joints[joint].turned <= limits[joint] + 1.0e-12);
        }
    }

    // 한도가 넉넉하면 없는 것과 같다.
    CcdChain chain(random, 6);
    CcdChain open = chain;
    const double wide[MaximumJoints] = {99.0, 99.0, 99.0, 99.0, 99.0, 99.0};
    const Vec3d goal = chain.joints[0].position + Vec3d(0.0, 0.0, 20.0);
    CHECK(chain.Solve(goal, {}, Span<const double>(wide, 6)) == open.Solve(goal));
}

TEST(CcdIk_BendsAStraightChain) {
    for (const bool startsFromTail : {true, false}) {
        CcdIkOptions options;
        options.startsFromTail = startsFromTail;
        options.maxIterations = 200;
        for (const double side : {0.0, 0.05}) {
            CcdChain chain(5);
            CHECK(chain.Solve(Vec3d(28.0, side, 0.0), options) <= options.precision);
        }
    }

    // 한 번에 도는 각이 0이면 굽히지도 않는다.
    CcdIkOptions still;
    still.stepLimit = 0.0;
    CcdChain chain(5);
    CHECK(chain.Solve(Vec3d(28.0, 0.0, 0.0), still) == 12.0);
    CHECK(chain.joints[4].position == Vec3d(40.0, 0.0, 0.0));
}

// 닿는 거리의 경계를 지날 때 튀지 않는다.
TEST(CcdIk_IsSteadyAtTheEndOfItsReach) {
    CcdChain last(8);
    for (double distance = 60.0; distance <= 80.0; distance += 0.02) {
        CcdChain chain(8);
        for (usize joint = 1; joint + 1 < chain.count; ++joint) {
            chain.joints[joint].position.z = joint % 2 == 0 ? 3.0 : 6.0;
        }

        chain.Remember();
        (void)chain.Solve(Vec3d(0.0, distance, 0.0));
        for (usize joint = 0; distance > 60.0 && joint < chain.count; ++joint) {
            CHECK(NearPoint(chain.joints[joint].position, last.joints[joint].position, 0.5));
        }

        last = chain;
    }
}

TEST(CcdIk_SurvivesDegenerateChains) {
    for (usize count = 2; count <= 6; ++count) {
        CcdChain chain(count);
        for (usize joint = 1; joint < count; joint += 2) {
            chain.joints[joint].position = chain.joints[joint - 1].position;
        }

        chain.Remember();
        for (const Vec3d& goal :
             {Vec3d(), Vec3d(5.0, 0.0, 0.0), Vec3d(0.0, 0.0, 1000.0), Vec3d(-1000.0, 0.0, 0.0)}) {
            for (CcdIkJoint& joint : chain.Joints()) {
                joint.turned = 100.0;
            }

            (void)chain.Solve(goal);
        }
    }

    // 마디가 하나면 목표 쪽을 본다.
    CcdChain pair(2);
    CcdIkOptions options;
    options.stepLimit = math::Pi<double>;
    CHECK(math::Abs(pair.Solve(Vec3d(0.0, 25.0, 0.0), options) - 15.0) < 1.0e-9);
    CHECK(NearPoint(pair.joints[1].position, Vec3d(0.0, 10.0, 0.0), 1.0e-9));
}

} // namespace rocks
