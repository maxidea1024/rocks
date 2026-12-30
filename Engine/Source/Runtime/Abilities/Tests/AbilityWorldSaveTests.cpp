#include "AbilitySaveTestSupport.h"

#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKitHandle.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/EffectRuleContext.h>
#include <Abilities/FindAbilitySystem.h>
#include <AbilitiesTestFixtures/TestEffectRule.generated.h>
#include <AbilitiesTestFixtures/TestEffectRule.h>
#include <AbilitiesTestFixtures/TestHeroActor.generated.h>
#include <AbilitiesTestFixtures/TestHeroActor.h>
#include <AbilitiesTestFixtures/TestPowerSet.generated.h>
#include <AbilitiesTestFixtures/TestPowerSet.h>
#include <Base/InitializerList.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <Platform/Fatal.h>
#include <SaveGame/SaveData.h>
#include <World/Level.generated.h>
#include <WorldSave/Tests/WorldSaveTestSupport.h>
#include <WorldSave/WorldSaveSubsystem.h>

// 레벨이 내려갔다 올라올 때 능력 컴포넌트가 스스로 저장하고 복구하는 것이다(Docs/Design/Abilities
// 10.3절 — AB8b).
namespace rocks::test {

namespace ability_world_save_tests_file {

namespace {

using abilities_fixture::TestEffectRule;
using abilities_fixture::TestHeroActor;
using abilities_fixture::TestPowerSet;
using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::AddAbilities;
using ability_test::SetSpec;
using ability_test::StartingSpec;
using ability_test::TestRuleCall;
using ability_test::TestVitalsSet;
using world_save_test::MapAsset;
using world_save_test::MoveRoot;
using world_save_test::PrepareBody;
using world_save_test::RootLocation;

constexpr Guid HeroEntity{0x41425756ull, 1};
constexpr Guid SpawnedEntity{0x41425756ull, 2};
constexpr float LostHealth = 40.0f;
constexpr float StartingHealthBonus = 10.0f;
constexpr float FullHealth = 100.0f;
constexpr uint32 LooseCount = 2;
// 처음 효과를 담은 패키지의 번호다.
constexpr uint64 StartingPackage = 1;
constexpr Vec3d MovedPlace(50.0, 0.0, 0.0);

// 리플렉션 없이 상태만 담는 저장 객체다.
struct PlainSave final : SaveData {
    using SaveData::SaveData;
};

// 능력 컴포넌트가 있는 Actor 하나가 든 레벨을 올리고 내린다. 컴포넌트는 체력의 최대를 늘리는
// 효과로 시작한다.
struct LevelScene : ability_test::SaveScene {
    LevelScene() noexcept
        : SaveScene(Span<const WorldSubsystemType>(&SaveType(), 1)), body(world.system) {
        // 먼저 만든 효과가 StartingPackage다.
        (void)Buff("maxHealth", StartingHealthBonus);
        buff = Buff("mana", 1.0f);
        (void)assets.AddRule<TestEffectRule>(buff);
        passive = assets.Definition();
    }

    static const WorldSubsystemType& SaveType() noexcept {
        static const WorldSubsystemType type = WorldSaveSubsystem::Type();
        return type;
    }

    // 에셋을 내고, saves를 켜거나 끈 컴포넌트가 든 레벨을 만들어 올린다.
    void Open(bool saves) noexcept {
        Publish();
        Author(saves);
        LoadLevel();
        Play();
    }

    void Author(bool saves) noexcept {
        WorldDesc desc;
        desc.name = "AbilityLevel";
        desc.context = {0x4142575352ull, 1};
        desc.timeStep = {AbilityScene::FrameSeconds, AbilityScene::LongestFrame, 8};
        desc.kind = WorldKind::Editor;
        desc.objects.names = &world.names;
        auto source = UniquePtr<World>::TryMake(world.system, world.system, world.types, desc);
        if (!source || !source.Value()->Initialize()) {
            platform::Fatal("Test editor world could not be made");
        }

        World& editor = *source.Value();
        auto made = editor.CreateLevel("Map");
        if (!made) {
            platform::Fatal("Test level could not be made");
        }

        const ObjectHandle actor =
            world_save_test::SpawnAs<Actor>(editor, made.Value(), HeroEntity);
        auto root = editor.AddComponent<SceneComponent>(actor);
        if (!root || !editor.With<Actor>(actor, [&](Actor& value) noexcept {
                return value.SetRootComponent(root.Value());
            })) {
            platform::Fatal("Test actor could not get a root");
        }

        body = LevelBodyEncodeResult(world.system);
        const SetSpec vitals{TypeIdOf<TestVitalsSet>(), {}};
        const StartingSpec first{Id(StartingPackage)};
        const ObjectHandle component = AddAbilities(editor, actor, Span<const SetSpec>(&vitals, 1),
                                                    Span<const StartingSpec>(&first, 1));
        if (!editor.With<AbilitySystemComponent>(component,
                                                 [saves](AbilitySystemComponent& value) noexcept {
                                                     value.SetSavesWithWorld(saves);
                                                 }) ||
            !EncodeLevelBody(world.system, editor.Objects(), world.types, editor.Access(),
                             made.Value(), LevelSaveConfig::Editor, body) ||
            !editor.Shutdown()) {
            platform::Fatal("Test level could not be saved");
        }
    }

    void LoadLevel() noexcept {
        // World를 담을 수 있고, 게임이 만든 Actor가 돌아올 레벨이다.
        LevelAdoptOptions options;
        options.main = true;
        options.levelAsset = MapAsset;
        auto prepared = PrepareBody(world.system, *world.world, body, Move(options));
        auto adopted = prepared ? AdoptPreparedLevel(*world.world, Move(prepared.Value()))
                                : Result<LevelAdoption>::Failure(prepared.Error());
        if (!adopted) {
            platform::Fatal("Test level could not be loaded");
        }

        level = adopted.Value().level;
    }

    // 에셋을 다 읽고 컴포넌트를 시작한다.
    void Play() noexcept {
        Settle();
        Advance(AbilityScene::FrameSeconds);
        Advance(AbilityScene::FrameSeconds);
    }

    void Unload() noexcept {
        if (!world.world->DestroyLevel(level)) {
            platform::Fatal("Test level could not be unloaded");
        }

        Advance(AbilityScene::FrameSeconds);
        if (world.world->HasLevel(level)) {
            platform::Fatal("Test level is still there");
        }
    }

    void Return() noexcept {
        Unload();
        LoadLevel();
        Play();
    }

    ObjectHandle Hero() noexcept {
        return world.world->FindActorByEntityId(HeroEntity);
    }

    ObjectHandle Component() noexcept {
        return FindAbilitySystem(*world.world, Hero());
    }

    AbilitySystemComponent& Abilities() noexcept {
        return world.Abilities(Component());
    }

    // World를 담은 byte다. 담지 못하면 Fatal이다.
    Array<uint8> Capture() noexcept {
        PlainSave data(world.system);
        Array<uint8> bytes(world.system);
        if (!world.world->GetSubsystem<WorldSaveSubsystem>()->Capture(*world.world, data) ||
            !data.ReadWorldState(MapAsset.value, bytes)) {
            platform::Fatal("Test world could not be captured");
        }

        return bytes;
    }

    // 체력을 잃고 효과와 능력, 태그를 얻고 자리를 옮긴다.
    void Change() noexcept {
        if (!Abilities().SetAttributeBase(keys.health, LostHealth) ||
            !MoveRoot(*world.world, Hero(), MovedPlace)) {
            platform::Fatal("Test actor could not be changed");
        }

        (void)Attach(Component(), buff);
        (void)Grant(Component(), passive);
        AddLoose(Component(), Rooted, LooseCount);
    }

    // Change가 바꾼 그대로인지다.
    bool IsChanged() noexcept {
        return Health(Component()) == LostHealth &&
               MaxHealth(Component()) == FullHealth + StartingHealthBonus &&
               Effects(Component()).Size() == 2 && Given(Component()).Size() == 1 &&
               Abilities().TagCount(world.Tag(Rooted)) == LooseCount &&
               RootLocation(*world.world, Hero()) == MovedPlace;
    }

    // 레벨이 준 그대로 처음 효과로 시작한 것인지다.
    bool IsNew() noexcept {
        return Health(Component()) == FullHealth &&
               MaxHealth(Component()) == FullHealth + StartingHealthBonus &&
               Effects(Component()).Size() == 1 && Given(Component()).IsEmpty() &&
               Abilities().TagCount(world.Tag(Rooted)) == 0 &&
               RootLocation(*world.world, Hero()) == Vec3d();
    }

    usize SavedActors() noexcept {
        return world.world->GetSubsystem<WorldSaveSubsystem>()->SavedActorCount();
    }

    // 마나를 늘린다. rules가 규칙의 호출을 적는다.
    ObjectHandle buff;
    ObjectHandle passive;
    LevelBodyEncodeResult body;
    ObjectHandle level;
};

} // namespace

// 켜 둔 컴포넌트는 부르지 않아도 저장하고 복구한다. 처음 효과를 다시 걸지 않는다. 거듭해도 같다.
TEST(AbilityWorldSave_ComesBackWithItsLevel) {
    LevelScene scene;
    scene.Open(true);
    REQUIRE(scene.IsNew());
    scene.Change();
    REQUIRE(scene.IsChanged());
    for (uint32 round = 0; round < 2; ++round) {
        scene.Return();
        CHECK(scene.IsChanged());
        CHECK(scene.Abilities().SavesWithWorld());
    }
}

// 받은 AbilityKit도 레벨과 함께 돌아온다. 돌아온 뒤에 빼면 준 것이 모두 사라진다.
TEST(AbilityWorldSave_KitsComeBack) {
    constexpr float KitStrength = 7.0f;
    LevelScene scene;
    const AttributeKey strength = AttributeKey::Of<TestPowerSet>("strength");
    const ObjectHandle kit = scene.assets.Kit();
    (void)scene.assets.AddKitSet(kit, TypeIdOf<TestPowerSet>());
    scene.assets.AddKitEffect(kit, scene.buff);
    scene.assets.AddKitAbility(kit, scene.passive);
    scene.Open(true);
    SoftObjectRef<AbilityKit> ref(scene.world.system);
    REQUIRE(ref.TryAssign(scene.assets.Get<AbilityKit>(kit).Id(), {}));
    REQUIRE(scene.Abilities().GiveKit(ref));
    scene.Settle();
    REQUIRE(scene.Abilities().SetAttributeBase(strength, KitStrength));
    for (uint32 round = 0; round < 2; ++round) {
        scene.Return();
        CHECK(scene.Abilities().IsKitReady(scene.Abilities().FindKit(ref)));
        CHECK(scene.world.Current(scene.Component(), strength) == KitStrength);
        CHECK(scene.Effects(scene.Component()).Size() == 2);
        CHECK(scene.Given(scene.Component()).Size() == 1);
    }

    CHECK(scene.Abilities().RemoveKit(scene.Abilities().FindKit(ref)) && scene.IsNew());
    CHECK(scene.Abilities().FindAttributeSet(TypeIdOf<TestPowerSet>()).IsNull());
}

// 끈 컴포넌트는 아무것도 담지 않는다. 이 컴포넌트 때문에 Actor의 위치가 저장되지도 않는다.
TEST(AbilityWorldSave_OffSavesNothing) {
    LevelScene scene;
    scene.Open(false);
    REQUIRE(scene.IsNew());
    scene.Change();
    scene.Return();
    CHECK(scene.IsNew());
    CHECK(scene.SavedActors() == 0);
}

// 게임 중에 켠 것도 돌아온다. 끄면 앞서 담은 것도 버린다.
TEST(AbilityWorldSave_TurnsOnAndOffDuringPlay) {
    LevelScene scene;
    scene.Open(false);
    scene.Change();
    scene.Abilities().SetSavesWithWorld(true);
    for (uint32 round = 0; round < 2; ++round) {
        scene.Return();
        CHECK(scene.IsChanged() && scene.Abilities().SavesWithWorld());
    }

    scene.Abilities().SetSavesWithWorld(false);
    scene.Return();
    CHECK(scene.IsNew() && !scene.Abilities().SavesWithWorld());
    CHECK(scene.SavedActors() == 0);
}

// 받은 상태를 복구하기 전에 꺼도 버린다. 레벨이 켜 둔 것이면 켜진 채로 새로 시작한다.
TEST(AbilityWorldSave_TurnedOffBeforeItRestores) {
    LevelScene scene;
    scene.Open(true);
    scene.Change();
    scene.Unload();
    scene.LoadLevel();
    scene.Abilities().SetSavesWithWorld(false);
    scene.Unload();
    CHECK(scene.SavedActors() == 0);
    scene.LoadLevel();
    scene.Play();
    CHECK(scene.IsNew() && scene.Abilities().SavesWithWorld());
}

// 레벨을 고쳐 끄면 옛 저장의 상태를 쓰지 않는다.
TEST(AbilityWorldSave_LevelThatTurnedItOffIgnoresTheOldState) {
    LevelScene scene;
    scene.Open(true);
    scene.Change();
    scene.Unload();
    scene.Author(false);
    scene.LoadLevel();
    scene.Play();
    CHECK(scene.Health(scene.Component()) == FullHealth);
    CHECK(scene.Effects(scene.Component()).Size() == 1);
    CHECK(scene.Given(scene.Component()).IsEmpty());
}

// 지금 World를 담아도 컴포넌트는 그대로 돈다. 그 뒤에 바뀐 것은 다음에 담는다.
TEST(AbilityWorldSave_CaptureDoesNotFreezeTheState) {
    LevelScene scene;
    scene.Open(true);
    const Array<uint8> started = scene.Capture();
    scene.Change();
    const Array<uint8> changed = scene.Capture();
    CHECK(scene.IsChanged());
    CHECK(changed != started);
    scene.Return();
    CHECK(scene.IsChanged());
}

// 복구하는 가운데 게임 코드가 World를 담으면 받은 상태를 그대로 다시 담는다.
TEST(AbilityWorldSave_GameCodeCapturesDuringTheRestore) {
    LevelScene scene;
    scene.Open(true);
    scene.Change();
    scene.Unload();
    scene.LoadLevel();
    const Array<uint8> received = scene.Capture();
    Array<uint8> during(scene.world.system);
    auto hook = decltype(scene.rules.hook)::TryCreate(
        scene.world.system, [&](TestRuleCall call, EffectRuleContext& context) noexcept {
            if (call == TestRuleCall::Attached && context.IsRestored()) {
                during = scene.Capture();
            }
        });
    REQUIRE(hook);
    scene.rules.hook = Move(hook.Value());
    scene.Play();
    scene.rules.hook.Reset();
    CHECK(!during.IsEmpty() && during == received);
    CHECK(scene.IsChanged());
}

// 수치의 hook 안에서는 상태를 읽을 수 없다. Error를 남기고 앞서 담은 것을 둔다.
TEST(AbilityWorldSave_CaptureInAnAttributeHookKeepsTheRecord) {
    LevelScene scene;
    scene.Open(true);
    scene.Change();
    struct Probe {
        LevelScene& scene;
        Array<uint8> bytes;
    } probe{scene, Array<uint8>(scene.world.system)};
    const Array<uint8> before = scene.Capture();
    TestVitalsSet& vitals = scene.world.Attached<TestVitalsSet>(scene.Component());
    vitals.hookData = &probe;
    vitals.currentHook = [](TestVitalsSet& set, const AttributeKey&, float, float) {
        auto& data = *static_cast<Probe*>(set.hookData);
        data.bytes = data.scene.Capture();
    };
    AbilityLogs logs;
    CHECK(scene.Abilities().SetAttributeBase(scene.keys.health, LostHealth / 2.0f));
    vitals.currentHook = nullptr;
    CHECK(logs.Took(1, 0, "could not be saved: Busy"));
    CHECK(!probe.bytes.IsEmpty() && probe.bytes == before);
}

// 시작하기 전에 레벨이 다시 내려가면 받은 상태를 그대로 넘긴다.
TEST(AbilityWorldSave_HandsOnWhatItDidNotRestore) {
    LevelScene scene;
    scene.Open(true);
    scene.Change();
    scene.Unload();
    scene.LoadLevel();
    scene.Unload();
    scene.LoadLevel();
    scene.Play();
    CHECK(scene.IsChanged());
}

// 시작한 적이 없는 컴포넌트에는 담을 상태가 없다. 다음에는 처음 효과로 시작한다.
TEST(AbilityWorldSave_NeverStartedComesBackNew) {
    LevelScene scene;
    scene.Publish();
    scene.Author(true);
    scene.LoadLevel();
    scene.Unload();
    scene.LoadLevel();
    scene.Play();
    CHECK(scene.IsNew());
}

// 시작하기 전에 게임이 직접 복구하면 받은 상태를 쓰지 않는다.
TEST(AbilityWorldSave_ManualRestoreReplacesTheReceivedState) {
    LevelScene scene;
    scene.Open(true);
    scene.Change();
    scene.Unload();
    scene.LoadLevel();
    const AbilitySaveState nothing(scene.world.system);
    const auto lease = scene.Abilities().PreloadState(nothing);
    REQUIRE(lease && scene.Abilities().RestoreState(nothing, lease.Value()));
    scene.Play();
    CHECK(scene.Health(scene.Component()) == FullHealth);
    CHECK(scene.Effects(scene.Component()).IsEmpty());
    CHECK(scene.Abilities().TagCount(scene.world.Tag(LevelScene::Rooted)) == 0);

    // 다음에는 지금 상태를 담는다.
    scene.Return();
    CHECK(scene.Effects(scene.Component()).IsEmpty());
}

// 직접 복구한 것은 시작하기 전에도 저장할 상태다. 처음 효과로 돌아가지 않는다.
TEST(AbilityWorldSave_ManualRestoreIsSavedBeforeTheStart) {
    LevelScene scene;
    scene.Publish();
    scene.Author(true);
    scene.LoadLevel();
    CHECK(scene.Abilities().SaveState().Error() == ErrorCode::NotReady);
    const AbilitySaveState nothing(scene.world.system);
    {
        const auto lease = scene.Abilities().PreloadState(nothing);
        REQUIRE(lease && scene.Abilities().RestoreState(nothing, lease.Value()));
    }

    CHECK(scene.Abilities().SaveState());
    scene.Unload();
    scene.LoadLevel();
    scene.Play();
    CHECK(scene.Effects(scene.Component()).IsEmpty());
    CHECK(scene.MaxHealth(scene.Component()) == FullHealth);
}

// 게임이 만든 Actor의 컴포넌트도 돌아온다. 코드가 붙이는 묶음은 깨어날 때 붙인다.
TEST(AbilityWorldSave_SpawnedActorComesBack) {
    LevelScene scene;
    scene.Open(true);
    World& world = *scene.world.world;
    REQUIRE(world.With<Actor>(
        world_save_test::SpawnAs<TestHeroActor>(world, scene.level, SpawnedEntity),
        [](Actor& actor) noexcept { actor.SetSavesWithWorld(true); }));
    scene.Play();
    const auto component = [&]() noexcept {
        return FindAbilitySystem(world, world.FindActorByEntityId(SpawnedEntity));
    };
    REQUIRE(scene.world.Abilities(component()).SetAttributeBase(scene.keys.health, LostHealth));
    (void)scene.Attach(component(), scene.buff);
    for (uint32 round = 0; round < 2; ++round) {
        scene.Return();
        REQUIRE(!component().IsNull());
        CHECK(scene.Health(component()) == LostHealth);
        CHECK(scene.Effects(component()).Size() == 1);
    }
}

} // namespace ability_world_save_tests_file

} // namespace rocks::test
