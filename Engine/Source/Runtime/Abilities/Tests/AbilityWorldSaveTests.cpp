#include "AbilitySaveTestSupport.h"

#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/FindAbilitySystem.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <Platform/Fatal.h>
#include <World/Level.generated.h>
#include <WorldSave/Tests/WorldSaveTestSupport.h>
#include <WorldSave/WorldSaveSubsystem.h>

// 레벨이 내려갔다 올라올 때 능력 컴포넌트가 스스로 저장하고 복구하는 것이다(Docs/Design/Abilities
// 10.3절 — AB8b).
namespace rocks::test {

namespace ability_world_save_tests_file {

namespace {

using ability_test::AbilityScene;
using ability_test::AddAbilities;
using ability_test::SetSpec;
using ability_test::StartingSpec;
using ability_test::TestVitalsSet;
using world_save_test::MoveRoot;
using world_save_test::PrepareBody;
using world_save_test::RootLocation;

constexpr Guid HeroEntity{0x41425756ull, 1};
constexpr float LostHealth = 40.0f;
constexpr float StartingHealthBonus = 10.0f;
constexpr float FullHealth = 100.0f;
constexpr uint32 LooseCount = 2;
// 처음 효과를 담은 패키지의 번호다.
constexpr uint64 StartingPackage = 1;
constexpr Vec3d MovedPlace(50.0, 0.0, 0.0);

// 능력 컴포넌트가 있는 Actor 하나가 든 레벨을 올리고 내린다. 컴포넌트는 체력의 최대를 늘리는
// 효과로 시작한다.
struct LevelScene : ability_test::SaveScene {
    LevelScene() noexcept
        : SaveScene(Span<const WorldSubsystemType>(&SaveType(), 1)), body(world.system) {
        // 먼저 만든 효과가 StartingPackage다.
        (void)Buff("maxHealth", StartingHealthBonus);
        buff = Buff("mana", 1.0f);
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
        auto prepared = PrepareBody(world.system, *world.world, body, {});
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

    // 체력을 잃고 효과와 태그를 얻고 자리를 옮긴다.
    void Change() noexcept {
        if (!Abilities().SetAttributeBase(keys.health, LostHealth) ||
            !MoveRoot(*world.world, Hero(), MovedPlace)) {
            platform::Fatal("Test actor could not be changed");
        }

        (void)Attach(Component(), buff);
        AddLoose(Component(), Rooted, LooseCount);
    }

    // Change가 바꾼 그대로인지다.
    bool IsChanged() noexcept {
        return Health(Component()) == LostHealth &&
               MaxHealth(Component()) == FullHealth + StartingHealthBonus &&
               Effects(Component()).Size() == 2 &&
               Abilities().TagCount(world.Tag(Rooted)) == LooseCount &&
               RootLocation(*world.world, Hero()) == MovedPlace;
    }

    // 레벨이 준 그대로 처음 효과로 시작한 것인지다.
    bool IsNew() noexcept {
        return Health(Component()) == FullHealth &&
               MaxHealth(Component()) == FullHealth + StartingHealthBonus &&
               Effects(Component()).Size() == 1 && Abilities().TagCount(world.Tag(Rooted)) == 0 &&
               RootLocation(*world.world, Hero()) == Vec3d();
    }

    usize SavedActors() noexcept {
        return world.world->GetSubsystem<WorldSaveSubsystem>()->SavedActorCount();
    }

    ObjectHandle buff;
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

} // namespace ability_world_save_tests_file

} // namespace rocks::test
