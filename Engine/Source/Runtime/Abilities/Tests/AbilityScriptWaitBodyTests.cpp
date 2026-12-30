#include "AbilityScriptWaitTestSupport.h"

#include <Ai/Tests/AiCookedSceneSupport.h>

#include <AssetRuntime/AssetManager.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>

// 능력 스크립트가 몸이 닿고 움직이는 것을 기다리는 시험이다(Docs/Design/Abilities 9.5절).
namespace rocks::test {

namespace ability_script_wait_body_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::EffectScene;
using ability_test::ScriptWaitScene;

constexpr Vec3d Far(200.0, 0.0, 0.0);
constexpr Vec3d Goal(100.0, 0.0, 0.0);
constexpr double Quarter = 0.25; // 초

struct BodyWaitScene : ScriptWaitScene {
    BodyWaitScene() noexcept : ScriptWaitScene(true) {
    }
};

// 커브 에셋 하나를 쿠킹한 World다.
struct CurveWaitScene : BodyWaitScene {
    static constexpr uint64 CookedContextHigh = 0x4142494c43555256ull; // "ABILCURV"
    static constexpr uint64 CurvePackage = EffectScene::FirstPackage + 1;

    CurveWaitScene() noexcept
        : curves(&world.dictionary, PackageKind::Cooked), cooked(curves.env, CookedContextHigh) {
        // 고르게 가는 것보다 두 배 빠르다.
        TangentCurve& curve =
            curves.Get<FloatCurveAsset>(curves.Representative(TypeIdOf<FloatCurveAsset>())).curve;
        auto package = curves.assets.TryPin<Package>(curves.access, curves.packages[0].Handle());
        if (!curve.TryAddKey(0.0f, 0.0f) || !curve.TryAddKey(1.0f, 2.0f) || !package ||
            !cooked.Add(Move(package.Value()), CurvePackage) || !cooked.Publish()) {
            platform::Fatal("Test curve could not be cooked");
        }

        assetManager = cooked.manager.Get();
    }

    // World가 AssetManager보다 먼저 끝난다.
    ~CurveWaitScene() {
        recording.Reset();
        world.End();
    }

    void Load() noexcept {
        const AssetId id = asset_test::FixedId(CurvePackage);
        AssetRequest request;
        request.id = id;
        request.expectedType = TypeIdOf<FloatCurveAsset>();
        const auto ticket = cooked.manager->RequestAsset(request);
        if (!ticket || !cooked.Settle()) {
            platform::Fatal("Test curve could not be loaded");
        }

        auto held = cooked.manager->AcquireResidentLease(id);
        if (!held) {
            platform::Fatal("Test curve did not stay loaded");
        }

        lease = Move(held.Value());
    }

    EffectScene curves;
    ai_cooked::AiCookedScene cooked;
    AssetLease lease;
};

} // namespace

TEST(AbilityScriptWait_HearsOverlaps) {
    BodyWaitScene scene;
    REQUIRE(scene.ready);
    (void)scene.EmbodyBox();
    const ObjectHandle enemy = scene.Box(Far);
    scene.SetObject(scene.Prepare("Touches"), "Touches.Enemy", scene.OwnerOf(enemy));
    scene.Frame();
    AbilityLogs logs;
    scene.Begin();
    scene.Frame();
    CHECK(scene.Has(0, 0) && scene.Checked(2));
    scene.Shift(enemy, -Far);
    scene.Frame();
    CHECK(scene.Has(1, 0) && scene.Checked(4));
    scene.Shift(enemy, Far);
    scene.Shift(enemy, -Far);
    scene.Frame();
    CHECK(scene.Has(12, 0) && logs.Took(0));
}

TEST(AbilityScriptWait_HearsHits) {
    BodyWaitScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle body = scene.EmbodyBox(CollisionResponse::Block);
    const ObjectHandle wall = scene.Box(Far, CollisionResponse::Block);
    scene.SetObject(scene.Prepare("Touches"), "Touches.Enemy", scene.OwnerOf(wall));
    scene.Frame();
    AbilityLogs logs;
    scene.Begin();
    scene.Shift(body, Far * 2.0, true);
    scene.Frame();
    CHECK(scene.Has(100, 0) && scene.Checked(4) && logs.Took(0));
}

// 몸이 없으면 닿을 것도 없다.
TEST(AbilityScriptWait_NeedsABodyToTouch) {
    BodyWaitScene scene;
    REQUIRE(scene.ready);
    AbilityLogs logs;
    scene.Begin("Touches");
    CHECK(scene.Has(0, 2222) && logs.Took(0, 6, "Ability.WaitHit"));
}

TEST(AbilityScriptWait_HearsMovementModes) {
    constexpr uint8 Climbing = 3;
    BodyWaitScene scene;
    REQUIRE(scene.ready);
    CharacterMovementComponent& movement = scene.Movement(scene.EmbodyCharacter());
    movement.SetMovementMode(MovementMode::Flying);
    AbilityLogs logs;
    scene.Begin("Moves");
    scene.Frame();
    CHECK(scene.Has(0, 0));
    movement.SetMovementMode(MovementMode::Custom, Climbing);
    scene.Frame();
    CHECK(scene.Has(10, 0) && scene.Checked(3));
    movement.SetMovementMode(MovementMode::Flying);
    scene.Frame();
    CHECK(scene.Has(21, 1) && logs.Took(0));
}

TEST(AbilityScriptWait_HearsVelocity) {
    BodyWaitScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.world.Spawn();
    const auto added = scene.TheWorld().AddComponent<ProjectileMovementComponent>(actor);
    REQUIRE(added);
    scene.Embody(actor);
    AbilityLogs logs;
    scene.Begin("Speeds");
    CHECK(scene.Has(0, 20) && logs.Took(0, 1, "Ability.WaitVelocity"));
    const auto move = [&](double speed) noexcept {
        CHECK(scene.world.Get<MovementComponent>(added.Value())
                  .SetVelocity(Vec3d(0.0, 0.0, speed))
                  .IsOk());
        scene.Frame();
        scene.Frame();
    };
    move(9.0);
    CHECK(scene.Has(0, 20));
    move(11.0);
    CHECK(scene.Has(1, 20));
    move(0.0);
    move(12.0);
    CHECK(scene.Has(2, 20) && logs.Took(0));

    // 잴 이동이 사라지면 스스로 끝난다. 그만둔 것이 아니다.
    REQUIRE(scene.TheWorld().DestroyComponent(added.Value()));
    scene.Frame();
    scene.Frame();
    scene.Frame();
    CHECK(scene.Has(2, 21) && logs.Took(0));
}

TEST(AbilityScriptWait_MovesTheBody) {
    BodyWaitScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.OwnerOf(scene.EmbodyBox());
    AbilityLogs logs;
    scene.Begin("Goes");
    scene.Frame(Quarter);
    CHECK(scene.IsAt(actor, Goal * Quarter) && scene.Checked(1));
    scene.Frame(1.0);
    CHECK(scene.IsAt(actor, Goal) && scene.Has(0, 0));
    scene.Frame();
    CHECK(scene.Has(1, 1) && scene.Checked(2) && logs.Took(0));
}

// 커브는 읽어 둔 것만 쓴다.
TEST(AbilityScriptWait_MovesAlongACurve) {
    CurveWaitScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.OwnerOf(scene.EmbodyBox());
    const ObjectHandle object = scene.Prepare("Goes");
    scene.SetAsset(object, "Goes.Curve", asset_test::FixedId(CurveWaitScene::CurvePackage));
    AbilityLogs logs;
    scene.Begin();
    CHECK(scene.Has(0, 2) && logs.Took(0, 2, "Ability.MoveToLocation"));
    scene.Frame(Quarter);
    CHECK(scene.IsAt(actor, Vec3d()));

    REQUIRE(scene.Abilities().CancelAbility(scene.ability));
    scene.Load();
    scene.Begin();
    scene.Frame(Quarter);
    CHECK(scene.IsAt(actor, Goal * (2.0 * Quarter)));
    scene.Frame(1.0);
    CHECK(scene.IsAt(actor, Goal));
    scene.Frame();
    CHECK(scene.Has(1, 3) && logs.Took(0));
}

} // namespace ability_script_wait_body_tests_file

} // namespace rocks::test
