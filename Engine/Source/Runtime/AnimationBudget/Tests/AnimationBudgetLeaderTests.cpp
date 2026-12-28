// leader pose로 이어진 묶음과 일을 줄이라는 알림의
// 시험이다(Docs/Design/AnimationBudget 2.1, 3.2절).
#include "AnimationBudgetScene.h"

namespace rocks::test {
namespace animation_budget_leader_tests_file {

using namespace animation_budget_fixture;

struct GroupScene : BudgetScene {
    // 앞의 둘이 묶음이고, 나머지는 예산을 모자라게 하는 군중이다. follower를 leader보다 먼저
    // 등록한다.
    explicit GroupScene(bool registersLeader = true) noexcept {
        if (!ready) {
            return;
        }

        follower = Add();
        leader = Add(InView, [&](BudgetedSkeletalMeshComponent& c) noexcept {
            c.autoRegister = registersLeader;
        });
        for (int index = 0; index < 6; ++index) {
            crowd = Add();
        }

        ready = !follower.IsNull() && !leader.IsNull() && !crowd.IsNull() && Follow(leader);
        Enable();
    }

    bool Follow(ObjectHandle target) noexcept {
        bool isSet = false;
        return Mesh(follower,
                    [&](BudgetedSkeletalMeshComponent& c) noexcept {
                        isSet = c.SetLeaderPoseComponent(target).IsOk();
                    }) &&
               isSet;
    }

    // 일을 줄이라는 알림을 receiver에 센다.
    bool Listen(ObjectHandle mesh, int& receiver) noexcept {
        return Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept {
            CHECK(c.workReductionChanged.TryAddLambda(
                [&receiver](bool reduced) noexcept { receiver += reduced ? 1 : -1; }));
        });
    }

    // 묶음을 가장 덜 중요하게 해서 가장 드물게 계산하게 한다.
    bool MakeGroupUnimportant() noexcept {
        AnimationBudgetPriority priority;
        priority.significance = -1.0f;
        const auto lower = [&](BudgetedSkeletalMeshComponent& c) noexcept {
            CHECK(c.SetBudgetPriority(priority));
        };
        return Mesh(follower, lower) && Mesh(leader, lower);
    }

    ObjectHandle follower;
    ObjectHandle leader;
    ObjectHandle crowd;
};

// 묶음은 하나로 세고, 따르는 것은 leader와 같은 프레임에 같은 pose를 보인다.
TEST(AnimationBudgetLeader_GroupMovesTogether) {
    GroupScene scene;
    REQUIRE(scene.ready);
    scene.Run(20);
    CHECK(scene.Budget().Stats().planned == 7);
    int held = 0;
    float last = scene.ArmOf(scene.leader);
    for (int frame = 0; frame < 30; ++frame) {
        scene.Run();
        const float now = scene.ArmOf(scene.leader);
        CHECK(scene.ArmOf(scene.follower) == now);
        held += now == last ? 1 : 0;
        last = now;
    }

    CHECK(held > 10);

    // 떼면 스스로 묶음이 되고 바로 계산한다.
    REQUIRE(scene.Follow({}));
    scene.Run();
    CHECK(scene.Budget().Stats().planned == 8 && scene.IsFresh(scene.follower));
}

// 따르는 것이 중요하면 묶음이 매 프레임 계산한다.
TEST(AnimationBudgetLeader_FollowerPriorityCounts) {
    GroupScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Mesh(scene.follower, [](BudgetedSkeletalMeshComponent& c) noexcept {
        AnimationBudgetPriority priority;
        priority.neverSkip = true;
        CHECK(c.SetBudgetPriority(priority));
    }));
    scene.Run(20);
    CHECK(scene.CountFresh(scene.leader, 20) == 20);
}

// 따르는 것에 바로 계산해 달라고 하면 leader가 계산한다.
TEST(AnimationBudgetLeader_RequestReachesTheLeader) {
    GroupScene scene;
    REQUIRE(scene.ready && scene.MakeGroupUnimportant());
    scene.Run(60);
    CHECK(scene.CountFresh(scene.leader, 20) <= 5);
    int requested = 0;
    for (int frame = 0; frame < 20; ++frame) {
        scene.Run();
        if (scene.IsFresh(scene.leader)) {
            continue;
        }

        REQUIRE(scene.Mesh(scene.follower,
                           [](BudgetedSkeletalMeshComponent& c) noexcept { c.RequestPoseNow(); }));
        scene.Run();
        CHECK(scene.IsFresh(scene.leader));
        CHECK(scene.ArmOf(scene.follower) == scene.ArmOf(scene.leader));
        ++requested;
    }

    CHECK(requested > 3);
}

// leader가 등록되지 않았으면 따르는 것도 배분에 넣지 않고 매 프레임 따라간다.
TEST(AnimationBudgetLeader_UnregisteredLeaderIsFollowedEveryFrame) {
    GroupScene scene(false);
    REQUIRE(scene.ready);
    scene.Run(20);
    CHECK(scene.Budget().Stats().planned == 6);
    for (int frame = 0; frame < 12; ++frame) {
        scene.Run();
        CHECK(scene.IsFresh(scene.leader));
        CHECK(scene.ArmOf(scene.follower) == scene.ArmOf(scene.leader));
    }

    // 배분에 든 채 leader가 등록을 풀어도 같다.
    REQUIRE(scene.Mesh(scene.leader, [&](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(scene.Budget().Register(c));
    }));
    scene.Run(20);
    CHECK(scene.Budget().Stats().planned == 7);
    REQUIRE(scene.Mesh(scene.leader, [&](BudgetedSkeletalMeshComponent& c) noexcept {
        scene.Budget().Unregister(c);
    }));
    scene.Run();
    CHECK(scene.Budget().Stats().planned == 6 && scene.IsFresh(scene.leader));
    CHECK(scene.ArmOf(scene.follower) == scene.ArmOf(scene.leader));
}

// leader의 Tick을 끄면 pose가 바뀌지 않으므로 묶음이 배분에서 빠진다.
TEST(AnimationBudgetLeader_StoppedLeaderRemovesTheGroup) {
    GroupScene scene;
    REQUIRE(scene.ready);
    scene.Run(10);
    REQUIRE(scene.Mesh(scene.leader, [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.SetTickEnabled(false));
    }));
    scene.Run();
    CHECK(scene.Budget().Stats().planned == 6);
}

// 묶음은 함께 줄이고 되돌린다. 듣지 않는 것에는 알리지 않는다.
TEST(AnimationBudgetLeader_GroupReducesWorkTogether) {
    GroupScene scene;
    REQUIRE(scene.ready);
    int leaderReduced = 0;
    int followerReduced = 0;
    REQUIRE(scene.Listen(scene.leader, leaderReduced));
    REQUIRE(scene.Listen(scene.follower, followerReduced));
    scene.Run(60);
    CHECK(leaderReduced == 1 && followerReduced == 1);
    CHECK(scene.Budget().Stats().reducedWork == 1);
    REQUIRE(scene.Mesh(scene.follower, [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.IsWorkReduced());
    }));
    REQUIRE(scene.Mesh(
        scene.crowd, [](BudgetedSkeletalMeshComponent& c) noexcept { CHECK(!c.IsWorkReduced()); }));

    // 등록을 풀면 바로 되돌리라고 알린다.
    REQUIRE(scene.Mesh(scene.follower, [&](BudgetedSkeletalMeshComponent& c) noexcept {
        scene.Budget().Unregister(c);
        CHECK(!c.IsWorkReduced());
    }));
    CHECK(followerReduced == 0 && leaderReduced == 1);

    // 여유가 돌아오면 되돌린다.
    AnimationBudgetParameters plenty = BudgetScene::Tight();
    plenty.budgetMs = 1000.0f;
    scene.Budget().SetParameters(plenty);
    scene.Run(60);
    CHECK(leaderReduced == 0);
}

// 이끄는 것이 없어지면 따르던 것은 스스로 묶음이 되어 바로 계산한다.
TEST(AnimationBudgetLeader_DestroyedLeaderFreesTheFollower) {
    GroupScene scene;
    REQUIRE(scene.ready);
    scene.Run(20);
    REQUIRE(scene.Current().DestroyActor(scene.OwnerOf(scene.leader)));
    scene.Run(2);
    CHECK(scene.Budget().Stats().planned == 7 && scene.IsFresh(scene.follower));
    scene.Run(60);
    CHECK(scene.Budget().Stats().skipping == 7);
}

// 앞의 처리기가 등록을 풀어도 뒤의 처리기는 마지막에 지금 값을 받는다.
TEST(AnimationBudgetLeader_EveryHandlerEndsWithTheCurrentValue) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Add();
    bool heardFirst = false;
    bool heardLast = false;
    int notices = 0;
    REQUIRE(scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.workReductionChanged.TryAddLambda([&](bool reduced) noexcept {
            heardFirst = reduced;
            if (reduced) {
                (void)scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& inner) noexcept {
                    scene.Budget().Unregister(inner);
                });
            }
        }));
        CHECK(c.workReductionChanged.TryAddLambda([&](bool reduced) noexcept {
            heardLast = reduced;
            ++notices;
        }));
    }));
    for (int index = 0; index < 6; ++index) {
        REQUIRE(!scene.Add().IsNull());
    }

    scene.Enable();
    scene.Run(60);
    REQUIRE(scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(!c.IsBudgeted() && !c.IsWorkReduced());
    }));
    CHECK(notices == 2 && !heardFirst && !heardLast);
}

// 처리기에서 등록해 자리가 늘어도 나머지에 그대로 알린다.
TEST(AnimationBudgetLeader_HandlersMayRegisterMore) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    constexpr usize Count = 6;
    int reduced = 0;
    for (usize index = 0; index < Count; ++index) {
        const ObjectHandle mesh = scene.Add();
        REQUIRE(scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept {
            CHECK(c.workReductionChanged.TryAddLambda([&](bool isReduced) noexcept {
                reduced += isReduced ? 1 : -1;
                for (int more = 0; isReduced && more < 8; ++more) {
                    CHECK(!scene.Add().IsNull());
                }
            }));
        }));
    }

    AnimationBudgetParameters parameters = BudgetScene::Tight();
    parameters.reducedWorkMinFrames = 1;
    parameters.reducedWorkMaxFrames = 1;
    parameters.reducedWorkMaxPerStep = 8;
    scene.Enable(parameters);
    scene.Run(60);
    CHECK(reduced == static_cast<int>(Count));
    CHECK(scene.Budget().Stats().planned == Count + Count * 8);
}

// 처리기가 컴포넌트를 없애고, 등록을 풀고, 새로 만들어도 된다.
TEST(AnimationBudgetLeader_HandlersMayChangeTheCrowd) {
    BudgetScene scene;
    REQUIRE(scene.ready);
    ObjectHandle meshes[8];
    int notices = 0;
    for (ObjectHandle& mesh : meshes) {
        mesh = scene.Add();
        REQUIRE(!mesh.IsNull());
        REQUIRE(scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept {
            CHECK(c.workReductionChanged.TryAddLambda([&](bool reduced) noexcept {
                if (!reduced) {
                    return;
                }

                ++notices;
                // 하나는 스스로 없어지고, 이웃 하나는 등록을 풀고, 새 메시가 빈 자리를 쓴다.
                (void)scene.Mesh(meshes[notices % 8],
                                 [&](BudgetedSkeletalMeshComponent& c) noexcept {
                                     scene.Budget().Unregister(c);
                                 });
                (void)scene.Current().DestroyActor(scene.OwnerOf(meshes[(notices + 3) % 8]));
                (void)scene.Add();
            }));
        }));
    }

    AnimationBudgetParameters parameters = BudgetScene::Tight();
    parameters.reducedWorkMinFrames = 1;
    parameters.reducedWorkMaxFrames = 1;
    parameters.reducedWorkMaxPerStep = 8;
    scene.Enable(parameters);
    scene.Run(60);
    CHECK(notices > 0);
    // 남은 등록은 모두 살아 있는 메시다.
    uint32 budgeted = 0;
    for (const ObjectHandle mesh : meshes) {
        (void)scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept {
            budgeted += c.IsBudgeted() ? 1 : 0;
        });
    }

    CHECK(scene.Budget().Stats().planned == budgeted + static_cast<uint32>(notices));
}

} // namespace animation_budget_leader_tests_file
} // namespace rocks::test
