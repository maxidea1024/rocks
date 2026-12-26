#include "CuePlayTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/Camera/SpringArmComponent.generated.h>
#include <World/Camera/SpringArmComponent.h>

// 연출을 낼 자리와 조건의 시험이다(Docs/Design/Abilities 8.4절).
namespace rocks::test {

namespace cue_place_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::CuePlayScene;
using List = AbilityCueList;

constexpr StringView Hit = "Team";
constexpr Vec3d Here(100.0, 200.0, 300.0);
constexpr Vec3d There(-50.0, 0.0, 10.0);
constexpr double ArmLength = 40.0;

// 한 번 낼 때 번호 1을 내는 연출 하나와, Here에 있는 대상이다.
struct PlaceScene : CuePlayScene {
    PlaceScene() noexcept : cue(Cue(Hit)) {
        (void)Add(cue, List::Executed, 1);
    }

    AbilityCue& Edit() noexcept {
        return assets.EditCue(cue);
    }

    // 에셋을 다 고친 뒤 부른다.
    void Begin() noexcept {
        Open();
        actor = SpawnAt(Here);
        component = world.Give(actor);
    }

    bool Plays(const AbilityCueParameters& parameters = {}) noexcept {
        Execute(component, Hit, parameters);
        return FrameTook({1});
    }

    bool Skips(const AbilityCueParameters& parameters = {}) noexcept {
        Execute(component, Hit, parameters);
        return FrameTook({});
    }

    // actor에 소켓이 하나 있는 컴포넌트를 더한다. 소켓은 뒤로 ArmLength만큼이다.
    ObjectHandle AddSocket() noexcept {
        auto arm = world.world->AddComponent<SpringArmComponent>(actor);
        if (!arm ||
            !world.Get<SpringArmComponent>(arm.Value())
                 .AttachTo(world.Get<Actor>(actor).RootComponent()) ||
            !world.Get<SpringArmComponent>(arm.Value()).SetTargetArmLength(ArmLength) ||
            !world.Frame()) {
            platform::Fatal("Test socket could not be added");
        }

        return arm.Value();
    }

    ObjectHandle Root() noexcept {
        return world.Get<Actor>(actor).RootComponent();
    }

    ObjectHandle cue;
    ObjectHandle actor;
    ObjectHandle component;
};

bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < CuePlayScene::Tolerance;
}

} // namespace

TEST(CuePlace_UsesTheTargetOrTheCue) {
    PlaceScene scene;
    scene.Begin();
    CHECK(scene.Plays() && scene.PlayedAt(Here));
    CHECK(scene.place.parent.IsNull() && scene.place.keepsScale && !scene.place.keepsRotation);

    AbilityCueParameters parameters;
    parameters.location = There;
    CHECK(scene.Plays(parameters) && scene.PlayedAt(There));
    CHECK(IsNear(scene.place.transform.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                 Vec3d(1.0, 0.0, 0.0)));
    // X축이 표면의 바깥을 본다.
    parameters.normal = Vec3d(0.0, 1.0, 0.0);
    CHECK(scene.Plays(parameters));
    CHECK(IsNear(scene.place.transform.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                 Vec3d(0.0, 1.0, 0.0)));

    // 신호가 고른 컴포넌트가 대상의 뿌리보다 먼저다.
    AbilityCueParameters attached;
    attached.attachComponent = scene.world.Get<Actor>(scene.SpawnAt(There)).RootComponent();
    CHECK(scene.Plays(attached) && scene.PlayedAt(There));
}

// 크기가 0이거나 비틀린 대상도 자리는 안다.
TEST(CuePlace_FindsTargetsWithoutAnExactTransform) {
    PlaceScene scene;
    scene.Begin();
    REQUIRE(scene.world.Get<SceneComponent>(scene.Root()).SetRelativeScale(Vec3d(0.0, 0.0, 0.0)));
    CHECK(scene.Plays() && scene.PlayedAt(Here));

    SceneComponent& root = scene.world.Get<SceneComponent>(scene.Root());
    REQUIRE(root.SetRelativeTransform(
        Transform(Rotator<double>{0.0, 90.0, 0.0}.ToQuaternion(), Here, Vec3d(1.0, 2.0, 1.0))));
    const ObjectHandle arm = scene.AddSocket();
    REQUIRE(scene.world.Get<SceneComponent>(arm).SetRelativeRotation(
        Rotator<double>{0.0, 45.0, 0.0}.ToQuaternion()));
    CHECK(!scene.world.Get<SceneComponent>(arm).TryWorldTransform());
    AbilityCueParameters parameters;
    parameters.attachComponent = arm;
    CHECK(scene.Plays(parameters) && scene.PlayedAt(Here));
}

// 자리를 지키며 붙을 수 없는 곳이면 가장 가까운 조상에 붙는다. 조상도 안 되면 그 자리에 놓아둔다.
TEST(CuePlace_AttachesWhereItCanStay) {
    PlaceScene scene;
    scene.Edit().placement.attach = CueAttach::Target;
    scene.Begin();
    SceneComponent& root = scene.world.Get<SceneComponent>(scene.Root());
    REQUIRE(root.SetRelativeTransform(
        Transform(Rotator<double>{0.0, 90.0, 0.0}.ToQuaternion(), Here, Vec3d(1.0, 2.0, 1.0))));
    const ObjectHandle arm = scene.AddSocket();
    REQUIRE(scene.world.Get<SceneComponent>(arm).SetRelativeRotation(
        Rotator<double>{0.0, 45.0, 0.0}.ToQuaternion()));
    AbilityCueParameters parameters;
    parameters.attachComponent = arm;
    CHECK(scene.Plays(parameters) && scene.PlayedAt(Here) && scene.place.parent == scene.Root());

    REQUIRE(scene.world.Get<SceneComponent>(scene.Root()).SetRelativeScale(Vec3d(1.0, 0.0, 1.0)));
    CHECK(scene.Plays(parameters) && scene.PlayedAt(Here) && scene.place.parent.IsNull());
    CHECK(scene.Plays() && scene.PlayedAt(Here) && scene.place.parent.IsNull());
}

// socket을 적지 않으면 컴포넌트 자신의 자리다. 스프링 암의 팔 끝이 아니다.
TEST(CuePlace_UsesTheComponentWithoutASocket) {
    PlaceScene scene;
    scene.Begin();
    AbilityCueParameters parameters;
    parameters.attachComponent = scene.AddSocket();
    CHECK(scene.Plays(parameters) && scene.PlayedAt(Here));
}

TEST(CuePlace_AttachesToTheTarget) {
    PlaceScene scene;
    CuePlacement& placement = scene.Edit().placement;
    placement.attach = CueAttach::Target;
    placement.overrideRotation = true;
    placement.rotation = Rotator<double>{0.0, 90.0, 0.0};
    placement.scale = Vec3d(2.0, 2.0, 2.0);
    scene.Begin();
    CHECK(scene.Plays() && scene.PlayedAt(Here));
    CHECK(scene.place.parent == scene.Root() && scene.place.socket.IsEmpty());
    CHECK(scene.place.keepsRotation && scene.place.keepsScale);
    CHECK(IsNear(scene.place.transform.scale, Vec3d(2.0, 2.0, 2.0)));
    CHECK(IsNear(scene.place.transform.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                 Vec3d(0.0, 1.0, 0.0)));

    // 맞은 자리에서 시작해 대상을 따라간다.
    AbilityCueParameters parameters;
    parameters.location = There;
    CHECK(scene.Plays(parameters) && scene.PlayedAt(There));
    CHECK(scene.place.parent == scene.Root());
}

TEST(CuePlace_FindsTheSocket) {
    PlaceScene scene;
    CuePlacement& placement = scene.Edit().placement;
    placement.attach = CueAttach::Target;
    placement.socket = scene.assets.Text(SpringArmComponent::SocketName);
    scene.Begin();
    const ObjectHandle arm = scene.AddSocket();
    // 소켓의 이름은 내는 동안만 유효하다.
    bool hasSocket = false;
    scene.OnPlay([&](int32 mark, CuePlayContext& context) noexcept {
        scene.Write(mark);
        scene.place = context.Place();
        hasSocket = context.Place().socket == SpringArmComponent::SocketName;
        return Result<void>::Success();
    });
    CHECK(scene.Plays() && hasSocket);
    CHECK(scene.place.parent == arm && scene.PlayedAt(Here + Vec3d(-ArmLength, 0.0, 0.0)));
}

TEST(CuePlace_WarnsOnceAboutAMissingSocket) {
    PlaceScene scene;
    scene.Edit().placement.socket = scene.assets.Text("hand_r");
    scene.Begin();
    AbilityLogs logs;
    CHECK(scene.Plays() && scene.PlayedAt(Here) && logs.Took(0, 1, "has no socket hand_r"));
    CHECK(scene.Plays() && logs.Took(0));
}

// 신호에 위치가 있고 붙이지도 않으면 소켓을 쓰지 않는다.
TEST(CuePlace_IgnoresASocketItDoesNotUse) {
    PlaceScene scene;
    scene.Edit().placement.socket = scene.assets.Text("hand_r");
    scene.Begin();
    AbilityLogs logs;
    AbilityCueParameters parameters;
    parameters.location = There;
    CHECK(scene.Plays(parameters) && scene.PlayedAt(There) && logs.Took(0));
}

// 신호를 보내고 사라진 대상은 보낸 때 있던 자리에 낸다.
TEST(CuePlace_RemembersWhereTheTargetWas) {
    PlaceScene scene;
    scene.Edit().placement.attach = CueAttach::Target;
    scene.Begin();
    scene.Execute(scene.component, Hit);
    REQUIRE(scene.world.world->DestroyActor(scene.actor));
    CHECK(scene.FrameTook({1}) && scene.PlayedAt(Here) && scene.place.parent.IsNull());
}

// 살아 있는 대상은 내는 때의 자리를 쓴다.
TEST(CuePlace_FollowsTheTargetUntilItPlays) {
    PlaceScene scene;
    scene.Begin();
    scene.Execute(scene.component, Hit);
    scene.MoveTo(scene.actor, There);
    CHECK(scene.FrameTook({1}) && scene.PlayedAt(There));
}

TEST(CuePlace_SkipsWithoutAPlace) {
    PlaceScene scene;
    scene.Begin();
    // 뿌리가 없는 Actor다.
    const ObjectHandle nowhere = scene.world.Give(scene.world.Spawn());
    scene.Execute(nowhere, Hit);
    CHECK(scene.FrameTook({}));
    AbilityCueParameters parameters;
    parameters.location = There;
    scene.Execute(nowhere, Hit, parameters);
    CHECK(scene.FrameTook({1}) && scene.PlayedAt(There));
}

TEST(CueCondition_ChecksTheSurface) {
    PlaceScene scene;
    REQUIRE(scene.Edit().condition.allowedSurfaces.TryPushBack(uint8{3}) &&
            scene.Edit().condition.allowedSurfaces.TryPushBack(uint8{0}));
    scene.Begin();
    AbilityCueParameters parameters;
    CHECK(scene.Plays(parameters));
    parameters.surfaceType = 3;
    CHECK(scene.Plays(parameters));
    parameters.surfaceType = 4;
    CHECK(scene.Skips(parameters));
    // 모르는 번호는 기본 표면이다.
    parameters.surfaceType = 200;
    CHECK(scene.Plays(parameters));
}

TEST(CueCondition_ChecksTheTagsWhenItPlays) {
    PlaceScene scene;
    scene.assets.AddTag(scene.Edit().condition.targetTags.required, "State.Rooted");
    scene.Begin();
    CHECK(scene.Skips());
    scene.Execute(scene.component, Hit);
    REQUIRE(scene.world.Abilities(scene.component).AddLooseTag(scene.world.Tag("State.Rooted")));
    CHECK(scene.FrameTook({1}));
}

// 누구의 화면인지는 일으킨 사람으로 본다. viewerSource를 바꾸면 대상으로 본다.
TEST(CueCondition_ChecksTheViewer) {
    for (const CueViewerSource source : {CueViewerSource::Instigator, CueViewerSource::Target}) {
        CuePlayScene scene;
        const ObjectHandle cue = scene.Cue(Hit);
        abilities_fixture::TestCueElement& mine = scene.Add(cue, List::Executed, 1);
        mine.overrideCondition = true;
        mine.condition.viewer = CueViewer::LocallyControlled;
        mine.condition.viewerSource = source;
        abilities_fixture::TestCueElement& others = scene.Add(cue, List::Executed, 2);
        others.overrideCondition = true;
        others.condition.viewer = CueViewer::NotLocallyControlled;
        others.condition.viewerSource = source;
        scene.Open();

        World& world = *scene.world.world;
        const auto controller = world.SpawnActor<PlayerController>();
        const auto pawn = world.SpawnActor<Pawn>();
        REQUIRE(controller && pawn);
        (void)scene.PlaceAt(pawn.Value(), Here);
        REQUIRE(scene.world.Get<PlayerController>(controller.Value()).Possess(pawn.Value()));
        const ObjectHandle state =
            scene.world.Get<PlayerController>(controller.Value()).PlayerStateHandle();
        const ObjectHandle plain = scene.SpawnAt(Here);
        // 플레이어의 Pawn이 일으킨 투사체다.
        const ObjectHandle arrow = scene.SpawnAt(Here);
        REQUIRE(scene.world.Get<Actor>(arrow).SetInstigator(pawn.Value()));
        const ObjectHandle component = scene.world.Give(scene.SpawnAt(Here));

        struct Case {
            ObjectHandle viewer;
            int32 mark;
        };

        for (const Case& one : {Case{pawn.Value(), 1}, Case{controller.Value(), 1}, Case{state, 1},
                                Case{arrow, 1}, Case{plain, 2}, Case{ObjectHandle{}, 2}}) {
            AbilityCueParameters parameters;
            parameters.location = Here;
            if (source == CueViewerSource::Instigator) {
                parameters.instigator = one.viewer;
            } else if (one.viewer.IsNull()) {
                continue;
            } else {
                REQUIRE(scene.world.Abilities(component).SetActors(one.viewer, one.viewer));
            }

            scene.Execute(component, Hit, parameters);
            CHECK(scene.FrameTook({one.mark}));
        }
    }
}

// 에셋의 조건을 함께 쓰는 항목은 뽑은 것을 나눠 쓴다. 따로 정한 항목은 따로 뽑는다.
TEST(CueCondition_SharesTheChance) {
    CuePlayScene scene;
    const ObjectHandle cue = scene.Cue(Hit);
    scene.assets.EditCue(cue).condition.chance = 0.5f;
    (void)scene.Add(cue, List::Executed, 1);
    (void)scene.Add(cue, List::Executed, 2);
    abilities_fixture::TestCueElement& own = scene.Add(cue, List::Executed, 3);
    own.overrideCondition = true;
    own.condition.chance = 0.5f;
    abilities_fixture::TestCueElement& never = scene.Add(cue, List::Executed, 4);
    never.overrideCondition = true;
    never.condition.chance = 0.0f;
    scene.Open();
    const ObjectHandle component = scene.world.Give(scene.SpawnAt(Here));

    constexpr uint32 Rounds = 400;
    uint32 together = 0;
    uint32 alone = 0;
    uint32 differs = 0;
    for (uint32 round = 0; round < Rounds; ++round) {
        scene.Execute(component, Hit);
        REQUIRE(scene.world.Frame());
        bool seen[5] = {};
        for (const int32 mark : scene.marks) {
            seen[mark] = true;
        }

        scene.marks.Clear();
        CHECK(seen[1] == seen[2] && !seen[4]);
        together += seen[1] ? 1u : 0u;
        alone += seen[3] ? 1u : 0u;
        differs += seen[1] != seen[3] ? 1u : 0u;
    }

    // 반의 확률을 400번 뽑으면 200의 둘레 50 안이다(표준 편차 10).
    CHECK(together > 150 && together < 250 && alone > 150 && alone < 250);
    CHECK(differs > 150 && differs < 250);
}

} // namespace cue_place_tests_file

} // namespace rocks::test
