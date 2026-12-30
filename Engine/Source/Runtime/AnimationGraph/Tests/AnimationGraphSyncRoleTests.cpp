#include "AnimationGraphSyncTestScene.h"

#include <Base/InitializerList.h>

// 동기 그룹에 들어가기와 이끄는 재생 고르기다(Docs/Design/AnimationGraph 7.1, 18.3절).
namespace animation_graph_sync_role_tests {

using namespace animation_graph_play_test;
using Role = AnimationSyncRole;

// 1초 걸음(0번)과 2초 걸음(1번)이다. 처음 갱신에서 0번이 이끌면 둘이 (0 → 0.125, 1 → 1.25)를 가고,
// 1번이 이끌면 (0.5 → 0.5625, 0 → 0.125)를 간다.
struct TwoSteps : SyncScene {
    TwoSteps(float firstWeight, Role firstRole, float secondWeight, Role secondRole) noexcept {
        Join(0, Short(), firstWeight, firstRole);
        Join(1, Long(), secondWeight, secondRole);
        started = StartProbe();
        CHECK(started);
    }

    bool FirstLed() const noexcept {
        return Went(0, 0.0, 0.125) && Went(1, 1.0, 1.25);
    }

    bool SecondLed() const noexcept {
        return Went(0, 0.5, 0.5625) && Went(1, 0.0, 0.125);
    }

    bool started = false;
};

TEST(AnimationGraphSyncRole_TheHeaviestLeads) {
    TwoSteps scene(0.75f, Role::CanLead, 0.25f, Role::CanLead);
    REQUIRE(scene.started);
    scene.Step(0.125);
    CHECK(scene.FirstLed());
    // 이끄는 재생이 바뀌어도 둘 다 있던 자리에서 이어 간다.
    scene.SetWeight(0, 0.25f);
    scene.SetWeight(1, 0.75f);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.125, 0.1875) && scene.Went(1, 1.25, 1.375));
}

TEST(AnimationGraphSyncRole_TiesGoToTheFirstUpdated) {
    TwoSteps scene(0.5f, Role::CanLead, 0.5f, Role::CanLead);
    REQUIRE(scene.started);
    scene.Step(0.125);
    CHECK(scene.FirstLed());
    scene.SwapFirstTwo();
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.125, 0.1875) && scene.Went(1, 1.25, 1.375));
}

TEST(AnimationGraphSyncRole_AlwaysLeadBeatsTheWeight) {
    TwoSteps scene(1.0f, Role::CanLead, 0.25f, Role::AlwaysLead);
    REQUIRE(scene.started);
    scene.Step(0.125);
    CHECK(scene.SecondLed());
}

TEST(AnimationGraphSyncRole_TheLastAlwaysLeadLeads) {
    TwoSteps scene(1.0f, Role::AlwaysLead, 0.25f, Role::AlwaysLead);
    REQUIRE(scene.started);
    scene.Step(0.125);
    CHECK(scene.SecondLed());
    scene.SwapFirstTwo();
    scene.Step(0.125);
    // 0번이 0.5625에서 스스로 간다. 그 끝의 짝은 2 × 0.6875 − 1이다.
    CHECK(scene.Went(0, 0.5625, 0.6875) && scene.Went(1, 0.125, 0.375));
}

TEST(AnimationGraphSyncRole_FollowersNeverLeadALeader) {
    TwoSteps scene(1.0f, Role::AlwaysFollow, 0.0f, Role::CanLead);
    REQUIRE(scene.started);
    scene.Step(0.125);
    CHECK(scene.SecondLed());
}

TEST(AnimationGraphSyncRole_TheHeaviestFollowerLeadsWithoutALeader) {
    TwoSteps scene(0.25f, Role::AlwaysFollow, 0.75f, Role::AlwaysFollow);
    REQUIRE(scene.started);
    scene.Step(0.125);
    CHECK(scene.SecondLed());
}

TEST(AnimationGraphSyncRole_ExclusiveLeadLeavesWhenItLoses) {
    {
        TwoSteps scene(1.0f, Role::CanLead, 0.25f, Role::ExclusiveLead);
        REQUIRE(scene.started);
        scene.Step(0.125);
        CHECK(scene.SecondLed());
    }

    // 나중에 갱신한 AlwaysLead가 이긴다.
    TwoSteps scene(0.25f, Role::AlwaysLead, 1.0f, Role::ExclusiveLead);
    REQUIRE(scene.started);
    scene.SwapFirstTwo();
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 0.0, 0.125));
}

TEST(AnimationGraphSyncRole_LeadWhenBlendedJoinsAfterItWasFull) {
    TwoSteps scene(0.5f, Role::CanLead, 0.5f, Role::LeadWhenBlended);
    REQUIRE(scene.started);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 0.0, 0.125));
    // 가중이 1이 된 갱신에는 아직 밖이다.
    scene.SetWeight(0, 0.0f);
    scene.SetWeight(1, 1.0f);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.125, 0.25) && scene.Went(1, 0.125, 0.25));
    // 들어오며 이끈다. 0번의 0.25초와 같은 지점은 1.5초다.
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.25, 0.3125) && scene.Went(1, 1.5, 1.625));
    // 가중이 줄어도 남고, 작으면 따른다.
    scene.SetWeight(0, 0.75f);
    scene.SetWeight(1, 0.25f);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.3125, 0.4375) && scene.Went(1, 1.625, 1.875));
}

TEST(AnimationGraphSyncRole_FollowWhenBlendedOnlyFollows) {
    TwoSteps scene(0.0f, Role::CanLead, 1.0f, Role::FollowWhenBlended);
    REQUIRE(scene.started);
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 0.0, 0.125));
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.125, 0.25) && scene.Went(1, 1.25, 1.5));
}

TEST(AnimationGraphSyncRole_BlendedRolesStartOverAfterABreak) {
    TwoSteps scene(0.0f, Role::CanLead, 1.0f, Role::FollowWhenBlended);
    REQUIRE(scene.started);
    scene.Step(0.125);
    scene.Step(0.125);
    CHECK(scene.Went(1, 1.25, 1.5));
    scene.Stop(1);
    scene.Step(0.125);
    // 쉬었다 돌아오면 다시 한 갱신을 밖에서 보낸다.
    scene.Join(1, 1, 0.5f, Role::FollowWhenBlended);
    scene.Step(0.125);
    CHECK(scene.Went(1, 1.5, 1.625));
    scene.Step(0.125);
    CHECK(scene.Went(1, 1.625, 1.75));
    scene.SetWeight(1, 1.0f);
    scene.Step(0.125);
    CHECK(scene.Went(1, 1.75, 1.875));
    // 0번은 0.75초에 있다. 그 짝은 0.5초다.
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.75, 0.875) && scene.Went(1, 0.5, 0.75));
}

// --- 표본 ---

TEST(AnimationGraphSyncRole_ASampleLeadsButDoesNotFollow) {
    TwoSteps scene(1.0f, Role::CanLead, 0.5f, Role::CanLead);
    REQUIRE(scene.started);
    scene.SampleAt(0, 0.0f);
    // 처음에는 지나간 것이 없다. 따르는 재생은 옮기기만 한다.
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.0, 0.0) && scene.Went(1, 1.0, 1.0));
    scene.SampleAt(0, 0.125f);
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 1.0, 1.25));
    // 지나가지 않고 뛰면 따르는 재생도 뛴다.
    scene.board.plays[0].advances = false;
    scene.SampleAt(0, 0.5f);
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.5, 0.5) && scene.Went(1, 0.0, 0.0));

    // 지면 혼자 정해진 시간에 있다.
    scene.board.plays[1].sync.role = Role::AlwaysLead;
    scene.SampleAt(0, 0.25f);
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.25, 0.25) && scene.Went(1, 0.0, 0.25));
}

TEST(AnimationGraphSyncRole_ASampleTreatsOtherRolesAsCanLead) {
    TwoSteps scene(1.0f, Role::AlwaysFollow, 0.5f, Role::CanLead);
    REQUIRE(scene.started);
    scene.SampleAt(0, 0.0f);
    scene.Step(0.25);
    scene.SampleAt(0, 0.125f);
    scene.Step(0.25);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 1.0, 1.25));
}

// --- 들어가지 않는 것 ---

TEST(AnimationGraphSyncRole_OnlyNamedGroupsAreMatched) {
    for (const AnimationSyncMethod method :
         {AnimationSyncMethod::None, AnimationSyncMethod::Group, AnimationSyncMethod::Graph}) {
        TwoSteps scene(0.75f, Role::CanLead, 0.25f, Role::CanLead);
        REQUIRE(scene.started);
        scene.board.plays[1].sync.method = method;
        if (method == AnimationSyncMethod::Group) {
            scene.board.plays[1].sync.group = Name();
        }

        scene.Step(0.125);
        CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 0.0, 0.125));
    }
}

TEST(AnimationGraphSyncRole_GroupsDoNotTouchEachOther) {
    SyncScene scene;
    const uint32 shortClip = scene.Short();
    const uint32 longClip = scene.Long();
    for (const uint32 slot : {0u, 2u}) {
        scene.Join(slot, shortClip, 0.75f);
        scene.Join(slot + 1, longClip, 0.25f);
    }

    for (const uint32 slot : {2u, 3u}) {
        scene.board.plays[slot].sync.group = scene.N("Hands");
        scene.board.plays[slot].rate = 2.0f;
    }

    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 1.0, 1.25));
    CHECK(scene.Went(2, 0.0, 0.25) && scene.Went(3, 1.0, 1.5));
}

TEST(AnimationGraphSyncRole_AClipWithoutLengthStaysOut) {
    SyncScene scene;
    scene.Join(0, scene.Short(), 0.25f);
    const uint32 still = scene.Unmarked(1);
    scene.clips.Clip(still).playLength = 0.0f;
    scene.Join(1, still, 0.75f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.0, 0.125) && scene.Went(1, 0.0, 0.0));
}

} // namespace animation_graph_sync_role_tests
