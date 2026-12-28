#include "IkTestBody.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <IkRig/FullBodyIk.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 에셋 없이 부르는 전신 풀이를 시험한다(Docs/Design/IkRig 4.6절).
namespace rocks {

namespace {

using ik_test::BodyBone;
using ik_test::BodyRig;
using ik_test::RandomRotation;
using ik_test::RandomVector;

struct alignas(FullBodyIkWorkspaceAlignment) WorkspaceBlock {
    uint8 bytes[FullBodyIkWorkspaceAlignment];
};

// BodyRig와 같은 문제를 SolveFullBodyIk에 준다. 골반이 0번 노드다.
struct NodeBody {
    explicit NodeBody(BodyRig& rig) noexcept
        : nodes(rig.allocator), pulls(rig.allocator), blocks(rig.allocator) {
        bool isWanted[BodyBone::Count] = {};
        isWanted[BodyBone::Pelvis] = true;
        for (usize goal = 0; goal < rig.goals.Size(); ++goal) {
            if (!rig.goals[goal].isEnabled) {
                continue;
            }

            for (int32 bone = static_cast<int32>(rig.goalBones[goal].bone);
                 bone > static_cast<int32>(BodyBone::Pelvis);
                 bone = rig.parents[static_cast<usize>(bone)]) {
                isWanted[bone] = true;
            }
        }

        // 뼈대가 이미 깊이 우선이다.
        for (uint32 bone = BodyBone::Pelvis; bone < BodyBone::Count; ++bone) {
            nodeOf[bone] = -1;
            if (isWanted[bone]) {
                AddNode(rig, bone);
            }
        }

        for (usize goal = 0; goal < rig.goals.Size(); ++goal) {
            if (rig.goals[goal].isEnabled) {
                FullBodyIkPull pull;
                pull.node = static_cast<uint32>(nodeOf[rig.goalBones[goal].bone]);
                pull.position = rig.goals[goal].position;
                pull.rotation = rig.goals[goal].rotation;
                pull.settings = rig.settings.goals[goal];
                CHECK(pulls.TryPushBack(pull));
            }
        }

        tuning.iterations = rig.settings.iterations;
        tuning.subIterations = rig.settings.subIterations;
        tuning.massMultiplier = rig.settings.massMultiplier;
        tuning.allowsStretch = rig.settings.allowsStretch;
        tuning.rootBehavior = rig.settings.rootBehavior;
        tuning.rootPrePull = rig.settings.rootPrePull;
        tuning.pullChainAlpha = rig.settings.pullChainAlpha;
        tuning.maxAngle = rig.settings.maxAngle;
        tuning.overRelaxation = rig.settings.overRelaxation;
    }

    void AddNode(BodyRig& rig, uint32 bone) noexcept {
        FullBodyIkNode node;
        node.parent = bone == BodyBone::Pelvis
                          ? -1
                          : nodeOf[static_cast<usize>(rig.parents[static_cast<usize>(bone)])];
        node.position = rig.Position(bone);
        node.rotation = rig.Rotation(bone);
        for (const FullBodyIkBone& setting : rig.settings.bones) {
            if (setting.bone == rig.boneNames[bone]) {
                node.settings = setting;
            }
        }

        nodeOf[bone] = static_cast<int32>(nodes.Size());
        CHECK(nodes.TryPushBack(node));
    }

    IkSolveOutcome Solve() noexcept {
        // 앞의 값이 남아 있어도 결과가 같아야 한다.
        const usize bytes = FullBodyIkWorkspaceBytes(nodes.Size(), pulls.Size());
        CHECK(blocks.TryResize((bytes + sizeof(WorkspaceBlock) - 1) / sizeof(WorkspaceBlock)));
        for (WorkspaceBlock& block : blocks) {
            for (uint8& byte : block.bytes) {
                byte = 0xA5;
            }
        }

        uint8* const memory = blocks.IsEmpty() ? nullptr : blocks[0].bytes;
        return SolveFullBodyIk(tuning, nodes.View(), pulls.View(), Span<uint8>(memory, bytes));
    }

    bool IsSameAs(Span<const FullBodyIkNode> other) const noexcept {
        for (usize node = 0; node < nodes.Size(); ++node) {
            if (nodes[node].position != other[node].position ||
                nodes[node].rotation != other[node].rotation) {
                return false;
            }
        }

        return true;
    }

    Array<FullBodyIkNode> nodes;
    Array<FullBodyIkPull> pulls;
    Array<WorkspaceBlock> blocks;
    FullBodyIkTuning tuning;
    int32 nodeOf[BodyBone::Count] = {};
};

FullBodyIkLimit RandomLimit(RandomStream& random) noexcept {
    FullBodyIkLimit limit;
    limit.mode = static_cast<FullBodyIkLimitMode>(random.NextInt32InRange(0, 2));
    limit.minimum = -40.0f * random.NextFloat01();
    limit.maximum = 40.0f * random.NextFloat01();
    return limit;
}

uint32 RandomBone(RandomStream& random) noexcept {
    return static_cast<uint32>(random.NextInt32InRange(BodyBone::Pelvis, BodyBone::Count - 1));
}

// 목표, 본의 설정, 푸는 정도가 모두 다른 몸이다.
struct RandomBody : BodyRig {
    RandomBody(RandomStream& random, int32 round) noexcept : BodyRig(random) {
        bool hasGoal[BodyBone::Count] = {};
        for (int32 goal = 0; goal <= round % 6; ++goal) {
            // 솔버는 목표를 이름으로 찾으므로 한 본에 하나만 놓는다.
            uint32 bone = RandomBone(random);
            while (hasGoal[bone]) {
                bone = RandomBone(random);
            }

            hasGoal[bone] = true;
            FullBodyIkGoal setting;
            setting.chainDepth = random.NextInt32InRange(0, 3);
            setting.strengthAlpha = random.NextFloat01();
            setting.pullChainAlpha = random.NextFloat01();
            setting.pinRotation = random.NextFloat01();
            AddBodyGoal(bone, setting);
        }

        for (int32 count = round % 5; count > 0; --count) {
            FullBodyIkBone& bone = BoneSettings(RandomBone(random));
            bone.rotationStiffness = random.NextFloat01();
            bone.positionStiffness = random.NextFloat01() * 0.5f;
            bone.limitX = RandomLimit(random);
            bone.limitY = RandomLimit(random);
            bone.limitZ = RandomLimit(random);
            bone.usesPreferredAngles = random.NextInt32InRange(0, 1) != 0;
            bone.preferredAngles = Vec3(10.0f, -20.0f, 30.0f);
        }

        settings.rootBehavior = static_cast<FullBodyIkRootBehavior>(round % 3);
        settings.allowsStretch = round % 7 == 0;
        settings.subIterations = round % 4 == 0 ? 5 : 0;
        settings.iterations = round % 11;
        // 범위 밖의 값도 솔버와 같이 자른다.
        settings.massMultiplier = 0.5f + random.NextFloat01();
        settings.rootPrePull.positionAlpha = random.NextFloat01() * 1.2f;
        settings.overRelaxation = 0.9f + random.NextFloat01();
        Finish();
        for (IkResolvedGoal& goal : goals) {
            goal.position += RandomVector(random, 40.0);
            goal.rotation = RandomRotation(random) * goal.rotation;
            goal.isEnabled = random.NextInt32InRange(0, 5) != 0;
        }
    }
};

} // namespace

// 에셋으로 부른 것과 비트까지 같다.
TEST(FullBodyIkFunction_MatchesTheSolver) {
    RandomStream random(6161);
    int32 solved = 0;
    for (int32 round = 0; round < 600; ++round) {
        RandomBody rig(random, round);
        NodeBody body(rig);
        const IkSolveOutcome outcome = body.Solve();
        CHECK(outcome == rig.Solve() && rig.ready);
        solved += outcome == IkSolveOutcome::Changed ? 1 : 0;
        for (uint32 bone = BodyBone::Pelvis; bone < BodyBone::Count; ++bone) {
            if (body.nodeOf[bone] >= 0) {
                const FullBodyIkNode& node = body.nodes[static_cast<usize>(body.nodeOf[bone])];
                CHECK(node.position == rig.Position(bone));
                CHECK(node.rotation == rig.Rotation(bone));
            }
        }
    }

    CHECK(solved > 500);
}

TEST(FullBodyIkFunction_LeavesAReachedBodyAlone) {
    RandomStream random(6262);
    BodyRig rig(random);
    rig.AddBodyGoal(BodyBone::LeftHand);
    REQUIRE(rig.Finish());
    NodeBody body(rig);
    NodeBody before(rig);
    CHECK(body.Solve() == IkSolveOutcome::Unchanged);
    CHECK(body.IsSameAs(before.nodes.View()));

    // 목표가 없으면 노드도 메모리도 없어도 된다.
    CHECK(SolveFullBodyIk({}, {}, {}, {}) == IkSolveOutcome::Unchanged);
}

// 목표로 가는 길에 없는 노드는 넣어도 바뀌지 않고, 다른 것의 결과를 바꾸지 않는다.
TEST(FullBodyIkFunction_IgnoresNodesWithoutGoals) {
    RandomStream random(6363);
    BodyRig rig(random);
    rig.AddBodyGoal(BodyBone::LeftHand);
    rig.AddBodyGoal(BodyBone::Head);
    REQUIRE(rig.Finish());
    rig.goals[0].position += Vec3d(20.0, 5.0, 30.0);
    NodeBody plain(rig);
    NodeBody padded(rig);
    padded.AddNode(rig, BodyBone::RightThigh);
    padded.AddNode(rig, BodyBone::RightCalf);
    const usize added = plain.nodes.Size();
    CHECK(plain.Solve() == IkSolveOutcome::Changed);
    CHECK(padded.Solve() == IkSolveOutcome::Changed);
    CHECK(plain.IsSameAs(padded.nodes.View()));
    CHECK(padded.nodes[added].position == rig.Position(BodyBone::RightThigh));
    CHECK(padded.nodes[added + 1].position == rig.Position(BodyBone::RightCalf));
}

// 한 노드의 목표가 둘이면 함께 끌고, 회전은 뒤의 것을 따른다.
TEST(FullBodyIkFunction_PullsOneNodeTwice) {
    RandomStream random(6565);
    BodyRig rig(random);
    rig.AddBodyGoal(BodyBone::LeftHand);
    REQUIRE(rig.Finish());
    NodeBody body(rig);
    FullBodyIkPull second = body.pulls[0];
    const Vec3d start = second.position;
    second.position += Vec3d(0.0, 0.0, 20.0);
    second.rotation = RandomRotation(random) * second.rotation;
    body.pulls[0].position += Vec3d(0.0, 0.0, 10.0);
    REQUIRE(body.pulls.TryPushBack(second));
    CHECK(body.Solve() == IkSolveOutcome::Changed);
    const FullBodyIkNode& hand = body.nodes[second.node];
    CHECK(hand.position.z > start.z + 5.0 && hand.position.z < start.z + 25.0);
    CHECK(ik_test::NearRotation(hand.rotation, second.rotation, 1.0e-6));
}

TEST(FullBodyIkFunction_RejectsBadValues) {
    const double infinity = platform::PlatformMath::Infinity<double>();
    void (*const spoil[])(NodeBody&, double) noexcept = {
        [](NodeBody& body, double bad) noexcept { body.nodes[2].position.y = bad; },
        [](NodeBody& body, double bad) noexcept { body.nodes[2].rotation.w = bad; },
        [](NodeBody& body, double bad) noexcept { body.pulls[0].position.z = bad; },
        [](NodeBody& body, double bad) noexcept { body.pulls[0].rotation.x = bad; },
        [](NodeBody& body, double bad) noexcept {
            body.nodes[1].settings.positionStiffness = static_cast<float>(bad);
        },
        [](NodeBody& body, double bad) noexcept {
            body.pulls[0].settings.strengthAlpha = static_cast<float>(bad);
        },
        [](NodeBody& body, double bad) noexcept { body.tuning.maxAngle = static_cast<float>(bad); },
        // 유한하지만 담을 수 없는 자리다.
        [](NodeBody& body, double) noexcept { body.pulls[0].position.x = 1.0e19; },
    };
    RandomStream random(6464);
    BodyRig rig(random);
    rig.AddBodyGoal(BodyBone::LeftHand);
    REQUIRE(rig.Finish());
    rig.goals[0].position += Vec3d(20.0, 5.0, 30.0);
    for (const auto change : spoil) {
        for (const double bad : {infinity, infinity - infinity}) {
            NodeBody body(rig);
            change(body, bad);
            Array<FullBodyIkNode> before(rig.allocator);
            CHECK(before.TryAppend(body.nodes.View()));
            CHECK(body.Solve() == IkSolveOutcome::Rejected);
            // 유한하지 않은 값은 자기와도 다르므로 다른 노드로 본다.
            CHECK(body.nodes[3].position == before[3].position);
            CHECK(body.nodes[0].rotation == before[0].rotation);
        }
    }
}

} // namespace rocks
