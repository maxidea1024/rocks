#include "CuePlayTestSupport.h"

#include <AbilitiesTestFixtures/TestCueReceiverActor.generated.h>
#include <AbilitiesTestFixtures/TestCueReceiverActor.h>
#include <Abilities/AbilityCueNotice.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Abilities/IAbilityCueSink.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/SoftObjectRef.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>
#include <World/Subsystem.h>

// 받은 신호로 연출 에셋을 찾고 내고 끄는 시험이다(Docs/Design/Abilities 8.5·8.6절).
namespace rocks::test {

namespace ability_cue_play_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::AbilityScene;
using ability_test::CuePlayScene;
using ability_test::EffectScene;
using List = AbilityCueList;

constexpr StringView Heavy = "Ability.Attack.Heavy";
constexpr StringView Light = "Ability.Attack.Light";
constexpr StringView Attack = "Ability.Attack";
constexpr StringView Team = "Team";
// game.abilities.cue_max_delay_ms의 기본값(500)보다 짧은 시간과 긴 시간이다(초).
constexpr double ShortWait = 0.3;
constexpr double LongWait = 0.6;

// 네 목록에 번호 1, 2, 3, 4가 하나씩 있는 연출이다.
ObjectHandle FullCue(CuePlayScene& scene, StringView tag,
                     Span<const uint64> members = {}) noexcept {
    const ObjectHandle cue = scene.Cue(tag, members);
    (void)scene.Add(cue, List::Started, 1);
    (void)scene.Add(cue, List::Loop, 2);
    (void)scene.Add(cue, List::Executed, 3);
    (void)scene.Add(cue, List::Removed, 4);
    return cue;
}

// Cue bundle로 읽는 에셋이 있는 연출과, 그 에셋을 가진 장면이다.
struct HeavyAssetScene : CuePlayScene {
    // opens가 거짓이면 에셋을 더 만든 뒤 스스로 연다.
    explicit HeavyAssetScene(bool opens = true) noexcept {
        effect = assets.Effect();
        needed[0] = LastPackage();
        cue = FullCue(*this, Heavy, Span<const uint64>(needed));
        for (const List list : {List::Started, List::Loop, List::Executed, List::Removed}) {
            const ObjectHandle element = assets.ListOf(cue, list).View()[0];
            if (!assets.Get<abilities_fixture::TestCueElement>(element).asset.TryAssign(
                    asset_test::FixedId(needed[0]), StringView())) {
                platform::Fatal("Test cue could not refer to its asset");
            }
        }

        if (opens) {
            Open();
        }

        actor = SpawnAt({});
        component = world.Give(actor);
    }

    void PreloadCue(StringView tag) noexcept {
        tags::TagIdSet cues(world.dictionary, system);
        if (!cues.TryAdd(world.Tag(tag))) {
            platform::Fatal("Test tags could not be kept");
        }

        Cues().PreloadCues(cues);
    }

    // 읽던 것이 끝난 다음 프레임이다.
    bool LoadedFrameTook(std::initializer_list<int32> expected) noexcept {
        Settle();
        return FrameTook(expected);
    }

    uint64 needed[1] = {};
    // needed의 에셋이다.
    ObjectHandle effect;
    ObjectHandle cue;
    ObjectHandle actor;
    ObjectHandle component;
};

// 연출보다 먼저 신호를 받겠다고 나선 곳이다.
class EarlyCueSink final : public WorldSubsystem, private IAbilityCueSink {
public:
    static WorldSubsystemType Type() noexcept {
        static const SubsystemKey dependencies[] = {SubsystemKeyOf<AbilityWorldSubsystem>()};
        WorldSubsystemType type;
        type.key = SubsystemKeyOf<EarlyCueSink>();
        type.name = "EarlyCueSink";
        type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
            auto made = UniquePtr<EarlyCueSink>::TryMake(allocator);
            return made ? Result<UniquePtr<WorldSubsystem>>::Success(
                              UniquePtr<WorldSubsystem>(Move(made.Value())))
                        : Result<UniquePtr<WorldSubsystem>>::Failure(made.Error());
        };
        type.dependencies = dependencies;
        return type;
    }

    Result<void> Initialize(World& world) noexcept override {
        return world.GetSubsystem<AbilityWorldSubsystem>()->SetCueSink(*this);
    }

    void Deinitialize(World& world) noexcept override {
        world.GetSubsystem<AbilityWorldSubsystem>()->ClearCueSink(*this);
    }

private:
    void HandleCue(World&, const AbilityCueNotice&) noexcept override {
    }

    void PreloadCues(const tags::TagIdSet&) noexcept override {
    }
};

struct HandlePair {
    ObjectHandle from;
    ObjectHandle to;

    static ObjectHandle Find(void* user, ObjectHandle handle) noexcept {
        const HandlePair& pair = *static_cast<const HandlePair*>(user);
        return handle == pair.from ? pair.to : handle;
    }
};

} // namespace

TEST(AbilityCuePlay_PlaysEachList) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Open();
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));

    scene.Execute(component, Heavy);
    // 보내는 자리에서는 내지 않는다.
    CHECK(scene.Took({}));
    CHECK(scene.FrameTook({3}));
    CHECK(scene.FrameTook({}));

    const AbilityCueHandle cue = scene.Start(component, Heavy);
    CHECK(scene.FrameTook({1, 2}));
    scene.Remove(component, cue);
    CHECK(scene.FrameTook({-2, 4}));
    CHECK(scene.FrameTook({}));

    // 한 프레임 안에 켜고 끄면 loop는 켜지 않는다.
    scene.Remove(component, scene.Start(component, Heavy));
    CHECK(scene.FrameTook({1, 4}));
}

TEST(AbilityCuePlay_TellsWhatItPlays) {
    CuePlayScene scene;
    const ObjectHandle cue = scene.Cue(Attack);
    (void)scene.Add(cue, List::Loop, 1);
    const AssetId asset = scene.assets.EditCue(cue).Id();
    scene.Open();
    const ObjectHandle actor = scene.SpawnAt({});
    const ObjectHandle component = scene.world.Give(actor);
    AbilityCueParameters parameters;
    parameters.normalizedMagnitude = 0.25f;
    bool isPlayed = false;
    scene.OnPlay([&](int32, CuePlayContext& context) noexcept {
        isPlayed = &context.GetWorld() == scene.world.world.Get() &&
                   context.Event() == AbilityCueEvent::Active &&
                   context.Tag() == scene.world.Tag(Heavy) && context.Cue() == asset &&
                   context.Component() == component && context.Target() == actor &&
                   context.Parameters().normalizedMagnitude == 0.25f && context.IsLoop();
        return Result<void>::Success();
    });
    (void)scene.Start(component, Heavy, parameters);
    CHECK(scene.world.Frame() && isPlayed);
}

// 맞는 에셋이 없으면 가장 가까운 조상의 것을 낸다. callParent면 조상의 것도 이어서 낸다.
TEST(AbilityCuePlay_FindsTheNearestAncestor) {
    CuePlayScene scene;
    const ObjectHandle heavy = scene.Cue(Heavy);
    (void)scene.Add(heavy, List::Executed, 1);
    (void)scene.Add(heavy, List::Loop, 2);
    scene.assets.EditCue(heavy).callParent = true;
    const ObjectHandle attack = scene.Cue(Attack);
    (void)scene.Add(attack, List::Executed, 3);
    (void)scene.Add(attack, List::Loop, 4);
    const ObjectHandle root = scene.Cue("Ability");
    (void)scene.Add(root, List::Executed, 5);
    scene.Open();
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));

    AbilityLogs logs;
    scene.Execute(component, Heavy);
    CHECK(scene.FrameTook({1, 3}));
    scene.Execute(component, Light);
    CHECK(scene.FrameTook({3}));
    scene.Execute(component, "Ability.Dash");
    CHECK(scene.FrameTook({5}));
    // 연출이 없는 신호는 흔하다.
    scene.Execute(component, Team);
    CHECK(scene.FrameTook({}) && logs.Took(0));

    // 켜 둔 것은 조상의 것도 함께 끈다.
    const AbilityCueHandle cue = scene.Start(component, Heavy);
    CHECK(scene.FrameTook({2, 4}));
    scene.Remove(component, cue);
    CHECK(scene.FrameTook({-2, -4}));
}

TEST(AbilityCuePlay_UsesTheFirstOfASharedTag) {
    CuePlayScene scene;
    (void)scene.Add(scene.Cue(Team), List::Executed, 1);
    (void)scene.Add(scene.Cue(Team), List::Executed, 2);
    scene.Publish();
    AbilityLogs logs;
    scene.Settle();
    CHECK(logs.Took(1, 0, "answer to the same tag"));
    scene.Execute(scene.world.Give(scene.SpawnAt({})), Team);
    CHECK(scene.FrameTook({1}));
}

TEST(AbilityCuePlay_SkipsCuesItCannotUse) {
    CuePlayScene scene;
    const ObjectHandle bad = scene.Cue(Heavy);
    (void)scene.Add(bad, List::Executed, 1);
    scene.assets.EditCue(bad).condition.chance = 2.0f;
    (void)scene.Add(scene.Cue(Attack), List::Executed, 2);
    scene.Publish();
    AbilityLogs logs;
    scene.Settle();
    CHECK(logs.Took(1, 0, "cannot be used"));
    CHECK(!scene.Cues().IsLoadingCues());
    scene.Execute(scene.world.Give(scene.SpawnAt({})), Heavy);
    CHECK(scene.FrameTook({2}));
}

TEST(AbilityCuePlay_WaitsForTheCues) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Publish();
    CHECK(scene.Cues().IsLoadingCues());
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));
    scene.Execute(component, Heavy);
    (void)scene.Start(component, Heavy);
    CHECK(scene.FrameTook({}));
    scene.Settle();
    CHECK(!scene.Cues().IsLoadingCues());
    CHECK(scene.FrameTook({3, 1, 2}));
}

TEST(AbilityCuePlay_WaitsForTheAssetsOfACue) {
    HeavyAssetScene scene;
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({}) && scene.world.Frame(ShortWait) && scene.Took({}));
    CHECK(scene.LoadedFrameTook({3}));
    // 한 번 읽으면 World가 끝날 때까지 쥔다.
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({3}));
}

TEST(AbilityCuePlay_ReadsAheadWhatItIsTold) {
    HeavyAssetScene scene;
    // 연출이 없는 태그는 읽을 것이 없다.
    scene.PreloadCue(Team);
    CHECK(!scene.Cues().IsLoadingCues());
    scene.PreloadCue(Heavy);
    scene.PreloadCue(Heavy);
    CHECK(scene.Cues().IsLoadingCues());
    scene.Settle();
    CHECK(!scene.Cues().IsLoadingCues());
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({3}));
}

// 테이블을 만들기 전에 받은 태그도 잊지 않는다. 조상 태그의 에셋이 쓰는 것도 읽는다.
TEST(AbilityCuePlay_ReadsAheadBeforeTheCuesAreKnown) {
    HeavyAssetScene scene(false);
    const ObjectHandle light = scene.Cue(Light);
    scene.assets.EditCue(light).callParent = true;
    const ObjectHandle attack = scene.Cue(Attack, Span<const uint64>(scene.needed));
    abilities_fixture::TestCueElement& element = scene.Add(attack, List::Executed, 5);
    REQUIRE(element.asset.TryAssign(asset_test::FixedId(scene.needed[0]), StringView()));
    scene.PreloadCue(Light);
    CHECK(!scene.Cues().IsLoadingCues());
    scene.Open();
    CHECK(!scene.Cues().IsLoadingCues());
    scene.Execute(scene.component, Light);
    CHECK(scene.FrameTook({5}));
    // 부탁하지 않은 것은 읽지 않았다.
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({}) && scene.Cues().IsLoadingCues());
    CHECK(scene.LoadedFrameTook({3}));
}

// 효과를 읽으면 그 효과의 연출도 읽는다.
TEST(AbilityCuePlay_ReadsAheadForAnEffect) {
    HeavyAssetScene scene(false);
    const ObjectHandle signal = scene.assets.Sub<EffectCue>(scene.effect);
    scene.assets.AddTag(scene.assets.Get<EffectCue>(signal).tags, Heavy);
    scene.assets.Append<AbilityEffect>(scene.effect, scene.assets.Edit(scene.effect).cues, signal);
    scene.Open();
    AbilityWorldSubsystem& abilities = *scene.world.world->GetSubsystem<AbilityWorldSubsystem>();
    REQUIRE(abilities.BindManager(*scene.cooked.manager));
    SoftObjectRef<AbilityEffect> ref(scene.system);
    REQUIRE(ref.TryAssign(asset_test::FixedId(scene.needed[0]), StringView()));
    const auto lease = abilities.Preload(ref);
    REQUIRE(lease);
    scene.Settle();
    CHECK(lease.Value().IsReady() && !scene.Cues().IsLoadingCues());
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({3}));
}

TEST(AbilityCuePlay_TellsWhenItCannotReadAhead) {
    HeavyAssetScene scene(false);
    AbilityLogs logs;
    scene.world.memory.FailOnAttempt(1);
    scene.PreloadCue(Heavy);
    scene.world.memory.DisableFailure();
    CHECK(logs.Took(1, 0, "could not be read ahead: OutOfMemory"));
    // 처음 쓸 때 읽는다.
    scene.Open();
    // 읽기를 시작하지 못해도 그렇다.
    scene.world.memory.FailOnAttempt(1);
    scene.PreloadCue(Heavy);
    scene.world.memory.DisableFailure();
    CHECK(logs.Took(1, 0, "could not be read ahead: OutOfMemory"));
    CHECK(!scene.Cues().IsLoadingCues());
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({}) && scene.LoadedFrameTook({3}) && logs.Took(0));

    // 번호가 뜻이 다른 태그는 읽지 않는다.
    tags::TagDictionary others(scene.system);
    scene.Cues().PreloadCues(tags::TagIdSet(others, scene.system));
    CHECK(logs.Took(1, 0, "from another dictionary"));
}

// 너무 늦은 한 번짜리는 버리고, 켜 두는 것은 늦어도 켠다.
TEST(AbilityCuePlay_DropsWhatIsTooLate) {
    HeavyAssetScene scene;
    AbilityLogs logs;
    scene.Execute(scene.component, Heavy);
    (void)scene.Start(scene.component, Heavy);
    CHECK(scene.FrameTook({}) && logs.Took(0));
    CHECK(scene.world.Frame(LongWait) && scene.Took({}));
    CHECK(logs.Took(0, 1, "was dropped because its assets were not loaded"));
    CHECK(scene.LoadedFrameTook({2}));
    // 읽고 나면 늦지 않는다. 프레임이 길어도 처음 보는 신호는 낸다.
    scene.Execute(scene.component, Heavy);
    CHECK(scene.world.Frame(LongWait) && scene.Took({3}) && logs.Took(0));
}

// 함께 낼 조상의 에셋만 늦어도 모두 읽은 뒤에 한꺼번에 낸다.
TEST(AbilityCuePlay_WaitsForTheParent) {
    CuePlayScene scene;
    const ObjectHandle heavy = scene.Cue(Heavy);
    (void)scene.Add(heavy, List::Executed, 1);
    scene.assets.EditCue(heavy).callParent = true;
    (void)scene.assets.Effect();
    const uint64 needed[] = {scene.LastPackage()};
    const ObjectHandle attack = scene.Cue(Attack, Span<const uint64>(needed));
    if (!scene.Add(attack, List::Executed, 2)
             .asset.TryAssign(asset_test::FixedId(needed[0]), StringView())) {
        platform::Fatal("Test cue could not refer to its asset");
    }

    scene.Open();
    scene.Execute(scene.world.Give(scene.SpawnAt({})), Heavy);
    CHECK(scene.FrameTook({}));
    scene.Settle();
    CHECK(scene.FrameTook({1, 2}));
}

TEST(AbilityCuePlay_DoesNotStartWhatEndedWhileLoading) {
    HeavyAssetScene scene;
    const AbilityCueHandle first = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameTook({}));
    scene.Remove(scene.component, first);
    CHECK(scene.FrameTook({}));
    CHECK(scene.LoadedFrameTook({1, 4}));
}

TEST(AbilityCuePlay_RestartsWhatEndedWhileLoading) {
    HeavyAssetScene scene;
    const AbilityCueHandle first = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameTook({}));
    scene.Remove(scene.component, first);
    (void)scene.Start(scene.component, Heavy);
    CHECK(scene.FrameTook({}));
    CHECK(scene.LoadedFrameTook({1, 4, 1, 2}));
}

// 멈춘 동안에는 늦어지지 않는다.
TEST(AbilityCuePlay_PauseDoesNotMakeItLate) {
    HeavyAssetScene scene;
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({}));
    scene.world.world->SetPaused(true);
    CHECK(scene.world.Frame(LongWait) && scene.Took({}));
    scene.Settle();
    CHECK(scene.FrameTook({}));
    scene.world.world->SetPaused(false);
    CHECK(scene.FrameTook({3}));
}

TEST(AbilityCuePlay_PlaysWithoutAssetsThatCannotBeLoaded) {
    HeavyAssetScene scene;
    for (auto& file : scene.cooked.io.files) {
        file.completeError = ErrorCode::NotFound;
    }

    AbilityLogs logs;
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({}));
    CHECK(scene.LoadedFrameTook({3}) && logs.Took(1, 0, "The assets of ability cue"));
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({3}) && logs.Took(0));
    CHECK(!scene.Cues().IsLoadingCues());
}

// 미리 읽다가 실패해도 불러오는 화면이 끝난다.
TEST(AbilityCuePlay_StopsReadingWhatIsBroken) {
    HeavyAssetScene scene;
    for (auto& file : scene.cooked.io.files) {
        file.completeError = ErrorCode::NotFound;
    }

    AbilityLogs logs;
    scene.PreloadCue(Heavy);
    CHECK(scene.Cues().IsLoadingCues());
    scene.Settle();
    CHECK(!scene.Cues().IsLoadingCues() && logs.Took(1, 0, "The assets of ability cue"));
    scene.Execute(scene.component, Heavy);
    CHECK(scene.FrameTook({3}) && logs.Took(0));
}

// 같은 신호를 여럿이 켜도 loop는 하나다. started는 올 때마다 낸다.
TEST(AbilityCuePlay_KeepsOneLoop) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Open();
    const ObjectHandle first = scene.world.Give(scene.SpawnAt({}));
    const ObjectHandle second = scene.world.Give(scene.SpawnAt({}));
    const AbilityCueHandle one = scene.Start(first, Heavy);
    const AbilityCueHandle two = scene.Start(first, Heavy);
    CHECK(scene.FrameTook({1, 2, 1}));
    (void)scene.Start(second, Heavy);
    CHECK(scene.FrameTook({1, 2}));
    scene.Remove(first, one);
    CHECK(scene.FrameTook({}));
    scene.Remove(first, two);
    CHECK(scene.FrameTook({-2, 4}));
}

// 대상이 사라지면 끄기만 하고 removed는 내지 않는다.
TEST(AbilityCuePlay_StopsWhenTheTargetGoes) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Open();
    const ObjectHandle actor = scene.SpawnAt({});
    (void)scene.Start(scene.world.Give(actor), Heavy);
    CHECK(scene.FrameTook({1, 2}));
    REQUIRE(scene.world.world->DestroyActor(actor));
    CHECK(scene.FrameTook({-2}));
    CHECK(scene.FrameTook({}));

    // 능력은 남고 몸만 사라져도 끈다.
    const ObjectHandle owner = scene.SpawnAt({});
    const ObjectHandle avatar = scene.SpawnAt({});
    const ObjectHandle component = scene.world.Give(owner);
    REQUIRE(scene.world.Abilities(component).SetActors(owner, avatar));
    const AbilityCueHandle cue = scene.Start(component, Heavy);
    CHECK(scene.FrameTook({1, 2}));
    REQUIRE(scene.world.world->DestroyActor(avatar));
    CHECK(scene.FrameTook({-2}));
    scene.Remove(component, cue);
    CHECK(scene.FrameTook({}));
}

// 신호에 위치가 있어도 몸이 사라졌으면 붙어 있는 것은 켜지 않고, 끝나는 것도 내지 않는다.
TEST(AbilityCuePlay_NeedsTheBodyEvenWithALocation) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Open();
    const ObjectHandle owner = scene.SpawnAt({});
    const ObjectHandle component = scene.world.Give(owner);
    AbilityCueParameters parameters;
    parameters.location = Vec3d(1.0, 2.0, 3.0);
    const ObjectHandle first = scene.SpawnAt({});
    REQUIRE(scene.world.Abilities(component).SetActors(owner, first));
    const AbilityCueHandle cue = scene.Start(component, Heavy, parameters);
    CHECK(scene.FrameTook({1, 2}));
    REQUIRE(scene.world.world->DestroyActor(first));
    CHECK(scene.FrameTook({-2}));
    scene.Remove(component, cue);
    CHECK(scene.FrameTook({}));

    // 내기 전에 몸이 사라졌다.
    const ObjectHandle second = scene.SpawnAt({});
    REQUIRE(scene.world.Abilities(component).SetActors(owner, second));
    (void)scene.Start(component, Heavy, parameters);
    REQUIRE(scene.world.world->DestroyActor(second));
    CHECK(scene.FrameTook({1}));
    CHECK(scene.FrameTook({}));
}

TEST(AbilityCuePlay_StopsWhenTheWorldEnds) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Open();
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));
    (void)scene.Start(component, Heavy);
    CHECK(scene.FrameTook({1, 2}));
    scene.Execute(component, Heavy);
    scene.world.End();
    CHECK(scene.Took({-2}));
}

// 에셋을 읽는 동안 World가 끝나면 늦게 온 답은 버린다.
TEST(AbilityCuePlay_EndsWhileLoading) {
    {
        CuePlayScene cues;
        (void)FullCue(cues, Heavy);
        cues.Publish();
        cues.Execute(cues.world.Give(cues.SpawnAt({})), Heavy);
        CHECK(cues.FrameTook({}));
        cues.world.End();
        cues.Settle();
        CHECK(cues.Took({}));
    }

    HeavyAssetScene assets;
    assets.Execute(assets.component, Heavy);
    CHECK(assets.FrameTook({}));
    assets.world.End();
    assets.Settle();
    CHECK(assets.Took({}));
}

// 켠 것을 끌 함수를 맡지 못하면 바로 끈다.
TEST(AbilityCuePlay_StopsWhatItCannotKeep) {
    CuePlayScene scene;
    (void)scene.Add(scene.Cue(Heavy), List::Loop, 1);
    scene.Open();
    scene.OnPlay([&](int32 mark, CuePlayContext& context) noexcept {
        scene.Write(mark);
        scene.world.memory.FailOnAttempt(1);
        Result<void> kept = context.StopWith([&](World&) noexcept { scene.Write(-1); });
        scene.world.memory.DisableFailure();
        return kept;
    });
    AbilityLogs logs;
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));
    const AbilityCueHandle cue = scene.Start(component, Heavy);
    CHECK(scene.FrameTook({1, -1}));
    CHECK(logs.Took(0, 1, "could not play loop 0: OutOfMemory"));
    scene.Remove(component, cue);
    CHECK(scene.FrameTook({}));
}

// 끝나지 않는 것을 한 번짜리 목록에 넣은 잘못이다. 켠 것은 바로 끈다.
TEST(AbilityCuePlay_StopWithNeedsALoop) {
    CuePlayScene scene;
    const ObjectHandle cue = scene.Cue(Heavy);
    (void)scene.Add(cue, List::Executed, 1);
    (void)scene.Add(cue, List::Executed, 2);
    scene.Open();
    scene.OnPlay([&](int32 mark, CuePlayContext& context) noexcept {
        scene.Write(mark);
        CHECK(!context.IsLoop());
        return mark == 1 ? context.StopWith([&](World&) noexcept { scene.Write(-1); })
                         : Result<void>::Success();
    });
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));
    AbilityLogs logs;
    scene.Execute(component, Heavy);
    // 실패한 항목 뒤의 것도 낸다.
    CHECK(scene.FrameTook({1, -1, 2}));
    CHECK(logs.Took(0, 1, "could not play executed 0: InvalidArgument"));
    // 같은 잘못은 한 번만 알린다.
    scene.Execute(component, Heavy);
    CHECK(scene.FrameTook({1, -1, 2}) && logs.Took(0));
}

// 내는 동안 보낸 신호는 다음 프레임에 낸다.
TEST(AbilityCuePlay_LeavesNewCuesForTheNextFrame) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Open();
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));
    scene.OnPlay([&](int32 mark, CuePlayContext&) noexcept {
        scene.Write(mark);
        // 줄이 옮겨질 만큼 보낸다.
        for (uint32 count = 0; count < 20 && scene.marks.Size() == 1; ++count) {
            scene.Execute(component, Heavy);
        }

        return Result<void>::Success();
    });
    scene.Execute(component, Heavy);
    CHECK(scene.world.Frame() && scene.marks.Size() == 1);
    CHECK(scene.world.Frame() && scene.marks.Size() == 21);
}

// 몸 Actor가 스스로 내면 에셋을 찾지 않는다.
TEST(AbilityCuePlay_AsksTheTargetFirst) {
    using abilities_fixture::TestCueReceiverActor;
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Open();
    const auto spawned = scene.world.world->SpawnActor<TestCueReceiverActor>();
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value();
    (void)scene.PlaceAt(actor, {});
    const ObjectHandle component = scene.world.Give(actor);
    uint32 asked = 0;
    CueReceiverAnswer answer = CueReceiverAnswer::Handled;
    TestCueReceiverActor& receiver = scene.world.Get<TestCueReceiverActor>(actor);
    scene.Connect(receiver.onReceive, [&](const AbilityCueNotice& notice) noexcept {
        ++asked;
        CHECK(notice.tag == scene.world.Tag(Heavy) && notice.component == component &&
              notice.target == actor && notice.context == nullptr);
        return answer;
    });
    scene.Execute(component, Heavy);
    CHECK(asked == 0);
    CHECK(scene.FrameTook({}) && asked == 1);

    answer = CueReceiverAnswer::PassOn;
    const AbilityCueHandle cue = scene.Start(component, Heavy);
    CHECK(scene.FrameTook({1, 2}) && asked == 3);
    // 끄는 신호를 스스로 다뤘어도 에셋이 켠 것은 끈다.
    answer = CueReceiverAnswer::Handled;
    scene.Remove(component, cue);
    CHECK(scene.FrameTook({-2}) && asked == 4);
    receiver.onReceive.Reset();
}

// 에셋을 기다리는 동안 다시 묻지 않는다.
TEST(AbilityCuePlay_AsksTheTargetOnce) {
    using abilities_fixture::TestCueReceiverActor;
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Publish();
    const auto spawned = scene.world.world->SpawnActor<TestCueReceiverActor>();
    REQUIRE(spawned);
    (void)scene.PlaceAt(spawned.Value(), {});
    uint32 asked = 0;
    TestCueReceiverActor& receiver = scene.world.Get<TestCueReceiverActor>(spawned.Value());
    scene.Connect(receiver.onReceive, [&](const AbilityCueNotice&) noexcept {
        ++asked;
        return CueReceiverAnswer::PassOn;
    });
    scene.Execute(scene.world.Give(spawned.Value()), Heavy);
    CHECK(scene.FrameTook({}) && scene.FrameTook({}) && asked == 1);
    scene.Settle();
    CHECK(scene.FrameTook({3}) && asked == 1);
    receiver.onReceive.Reset();
}

// 스크립트를 다시 만들어 객체가 바뀌어도 켜 둔 것과 기다리는 것이 새 객체를 따른다.
TEST(AbilityCuePlay_FollowsRegeneratedObjects) {
    CuePlayScene scene;
    const ObjectHandle cue = scene.Cue(Heavy);
    (void)scene.Add(cue, List::Loop, 1);
    (void)scene.Add(cue, List::Executed, 2);
    scene.Open();
    const ObjectHandle old = scene.SpawnAt({});
    const ObjectHandle renewed = scene.SpawnAt({});
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));
    REQUIRE(scene.world.Abilities(component).SetActors(old, old));
    (void)scene.Start(component, Heavy);
    CHECK(scene.FrameTook({1}));

    AbilityCueParameters parameters;
    parameters.instigator = old;
    scene.Execute(component, Heavy, parameters);
    HandlePair moved{old, renewed};
    REQUIRE(scene.world.world->RemapRegeneratedHandles(&HandlePair::Find, &moved));
    REQUIRE(scene.world.world->DestroyActor(old));
    bool isMoved = false;
    scene.OnPlay([&](int32 mark, CuePlayContext& context) noexcept {
        scene.Write(mark);
        isMoved = context.Target() == renewed && context.Parameters().instigator == renewed;
        return Result<void>::Success();
    });
    // 켜 둔 것은 꺼지지 않는다.
    CHECK(scene.FrameTook({2}) && isMoved);
}

// 컴포넌트가 다시 만들어지며 온 Removed는 끄기만 한다. 게임이 끝낸 것이 아니다.
TEST(AbilityCuePlay_OnlyStopsForARegeneratedComponent) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Open();
    const ObjectHandle actor = scene.SpawnAt({});
    const ObjectHandle old = scene.world.Give(actor);
    const AbilityCueHandle cue = scene.Start(old, Heavy);
    CHECK(scene.FrameTook({1, 2}));
    scene.Remove(old, cue);
    HandlePair moved{old, scene.world.Give(scene.SpawnAt({}))};
    REQUIRE(scene.world.world->RemapRegeneratedHandles(&HandlePair::Find, &moved));
    CHECK(scene.FrameTook({-2}));
}

// 줄을 늘리지 못해도 켜 둔 것은 꺼진다.
TEST(AbilityCuePlay_StopsEvenWithoutMemory) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    scene.Open();
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));
    const AbilityCueHandle cue = scene.Start(component, Heavy);
    CHECK(scene.FrameTook({1, 2}));

    // 줄의 자리를 모두 쓴다.
    AbilityLogs logs;
    scene.world.memory.FailOnAttempt(1);
    uint32 sent = 0;
    while (scene.world.memory.Attempts() == 0 && sent < 1000) {
        scene.Execute(component, Heavy);
        ++sent;
    }

    CHECK(logs.Took(1, 0, "An ability cue was dropped"));
    scene.world.memory.FailOnAttempt(1);
    scene.Remove(component, cue);
    scene.world.memory.DisableFailure();
    CHECK(logs.Took(1, 0, "An ability cue was dropped"));
    REQUIRE(scene.world.Frame());
    REQUIRE(scene.marks.Size() == sent);
    CHECK(scene.marks[0] == -2 && scene.marks.Last() == 3);
}

TEST(AbilityCueSubsystem_BindsOneManager) {
    CuePlayScene scene;
    (void)FullCue(scene, Heavy);
    CHECK(!scene.Cues().IsLoadingCues());
    // 읽을 곳이 없으면 한 번만 알린다.
    const ObjectHandle component = scene.world.Give(scene.SpawnAt({}));
    AbilityLogs logs;
    scene.Execute(component, Heavy);
    CHECK(scene.FrameTook({}) && logs.Took(0, 1, "this world has no assets"));
    CHECK(scene.FrameTook({}) && logs.Took(0));

    scene.Open();
    CHECK(scene.Cues().BindManager(*scene.cooked.manager));
    CuePlayScene* const mine = &scene;
    EffectScene otherAssets(&scene.world.dictionary, PackageKind::Cooked);
    ai_cooked::AiCookedScene other(otherAssets.env, CuePlayScene::CookedContextHigh + 1);
    REQUIRE(other.Publish());
    CHECK(mine->Cues().BindManager(*other.manager).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.FrameTook({3}));
}

// 능력 체계가 없는 World에는 만들지 않는다. 태그를 모르는 World는 연출을 찾지 못한다.
TEST(AbilityCueSubsystem_ExistsWithTheAbilities) {
    const WorldSubsystemType type = AbilityCueSubsystem::Type();
    const Span<const WorldSubsystemType> extra(&type, 1);
    for (const WorldKind kind : {WorldKind::Editor, WorldKind::Preview, WorldKind::Tryout}) {
        AbilityLogs logs;
        AbilityScene scene(kind, true, {}, false, extra);
        REQUIRE(scene.Ready());
        const bool exists = scene.world->GetSubsystem<AbilityCueSubsystem>() != nullptr;
        CHECK(exists == (kind != WorldKind::Editor));
        CHECK(logs.Took(0));
    }

    // 신호를 받는 곳은 하나다.
    const WorldSubsystemType both[] = {EarlyCueSink::Type(), type};
    CHECK(!AbilityScene(WorldKind::Game, true, {}, false, Span<const WorldSubsystemType>(both))
               .Ready());

    AbilityScene untagged(WorldKind::Game, false, {}, false, extra);
    REQUIRE(untagged.Ready());
    EffectScene assets;
    ai_cooked::AiCookedScene cooked(assets.env, CuePlayScene::CookedContextHigh);
    REQUIRE(cooked.Publish());
    CHECK(
        untagged.world->GetSubsystem<AbilityCueSubsystem>()->BindManager(*cooked.manager).Error() ==
        ErrorCode::Unsupported);
}

} // namespace ability_cue_play_tests_file

} // namespace rocks::test
