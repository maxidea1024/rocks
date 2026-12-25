#include "CuePlayTestSupport.h"

#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffect.h>
#include <AssetRuntime/AssetManager.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringView.h>
#include <Object/SoftObjectRef.h>

// 다시 저장한 연출 에셋과 그것이 쓰는 에셋을 도는 World가 따라가는 시험이다(Docs/Design/Abilities
// 3.7절).
namespace rocks::test {

namespace ability_cue_refresh_tests_file {

namespace {

using ability_test::AbilityLogs;
using ability_test::CuePlayScene;
using ability_test::CueScene;
using ability_test::CueVersion;
using ability_test::EffectScene;
using List = AbilityCueList;

constexpr StringView Heavy = "Ability.Attack.Heavy";
constexpr StringView Light = "Ability.Attack.Light";
constexpr StringView Attack = "Ability.Attack";

// 모든 장면이 만드는 에셋의 순서다. 앞의 둘은 연출이 쓰는 에셋이다.
constexpr uint64 First = 1;
constexpr uint64 Second = 2;
constexpr uint64 MainCue = 3;
constexpr uint64 OtherCue = 4;
constexpr int32 OtherMark = 100;

// MainCue의 내용이다. executed는 mark를, loop는 mark + 1을, removed는 mark + 2를 적는다.
struct CueData {
    StringView tag = Heavy;
    int32 mark = 1;
    // executed가 쓰는 에셋이다. 0이면 없다.
    uint64 needs = 0;
    // 참이면 연출을 쓸 수 없다.
    bool isBroken = false;
    StringView otherTag = Attack;
};

uint64 PackageOf(uint64 order) noexcept {
    return EffectScene::FirstPackage + order;
}

// scene은 CuePlayScene이나 CueVersion이다. needed는 쿠킹이 끝날 때까지 산다.
template <class Scene>
void MakeAssets(Scene& scene, const CueData& data, uint64 (&needed)[1]) noexcept {
    CueScene& assets = scene.assets;
    for (const float scale : {1.0f, 2.0f}) {
        const ObjectHandle effect = assets.Effect();
        (void)assets.Modifier(effect, "maxHealth", AttributeOp::Add,
                              assets.Leveled(effect, scale * static_cast<float>(data.mark)));
    }

    needed[0] = PackageOf(data.needs);
    const ObjectHandle main =
        scene.Cue(data.tag, data.needs == 0 ? Span<const uint64>() : Span<const uint64>(needed));
    abilities_fixture::TestCueElement& executed = assets.AddElement(main, List::Executed);
    executed.mark = data.mark;
    executed.strength = data.isBroken ? -1.0f : 1.0f;
    if (data.needs != 0 &&
        !executed.asset.TryAssign(asset_test::FixedId(needed[0]), StringView())) {
        platform::Fatal("Test cue could not refer to its asset");
    }

    assets.AddElement(main, List::Loop).mark = data.mark + 1;
    assets.AddElement(main, List::Removed).mark = data.mark + 2;
    assets.AddElement(scene.Cue(data.otherTag), List::Executed).mark = OtherMark;
}

struct SavedCue : CueVersion {
    explicit SavedCue(const CueData& data) noexcept {
        MakeAssets(*this, data, needed);
    }

    uint64 needed[1] = {};
};

// 다시 저장할 수 있는 연출을 읽은 장면이다.
struct CueRefreshScene : CuePlayScene {
    explicit CueRefreshScene(const CueData& data = {}, bool refreshable = true) noexcept {
        MakeAssets(*this, data, needed);
        // 기본 장면이 하는 일에, 첫 판은 First를, 다음 판은 Second를 쓸 수 있었는지를 더한다.
        OnPlay([this](int32 mark, CuePlayContext& context) noexcept {
            Write(mark);
            const uint64 order = mark < OtherMark && mark > 10 ? Second : First;
            const auto lease = context.LoadedAsset(asset_test::FixedId(PackageOf(order)));
            loaded = lease ? lease.Value().Object() : ObjectHandle{};
            return context.IsLoop()
                       ? context.StopWith([this, mark](World&) noexcept { Write(-mark); })
                       : Result<void>::Success();
        });
        cooked.refreshable = refreshable;
        Open();
        component = world.Give(SpawnAt({}));
    }

    // 신호 하나를 보내고 그 프레임에 적힌 것이 expected인지다.
    bool Plays(StringView tag, std::initializer_list<int32> expected) noexcept {
        Execute(component, tag);
        return FrameTook(expected);
    }

    // 이펙트와 소리까지 읽어 둔다.
    void ReadAssets() noexcept {
        Execute(component, Heavy);
        const bool waited = world.Frame() && marks.IsEmpty();
        Settle();
        if (!waited || !world.Frame() || marks.Size() != 1) {
            platform::Fatal("Test cue could not be played");
        }

        marks.Clear();
    }

    // 읽던 것을 한 단계만 나아가게 한다.
    void Step() noexcept {
        cooked.io.Complete();
        cooked.worker.RunAll();
        if (!cooked.manager->Pump()) {
            platform::Fatal("Test assets could not be loaded");
        }
    }

    uint32 LiveLeases() noexcept {
        AssetManagerSnapshot snapshot(system);
        if (!cooked.manager->Describe(snapshot)) {
            platform::Fatal("Test assets could not be described");
        }

        return snapshot.liveLeases;
    }

    uint64 needed[1] = {};
    // 마지막으로 낸 항목이 쓸 에셋이다. 읽지 않았으면 null이다.
    ObjectHandle loaded;
    ObjectHandle component;
};

} // namespace

// 켜 둔 연출은 옛 판으로 끝나고 다음 신호부터 새 판이다.
TEST(AbilityCueRefresh_NextCueUsesTheNewVersion) {
    SavedCue next({.mark = 11});
    CueRefreshScene scene;
    AbilityLogs logs;
    const AbilityCueHandle cue = scene.Start(scene.component, Heavy);
    CHECK(scene.FrameTook({2}));
    next.Save(scene, MainCue);
    // 새 판을 읽기 전이다.
    CHECK(scene.Plays(Heavy, {1}));
    CHECK(!scene.Cues().IsLoadingCues());
    scene.Settle();
    scene.Execute(scene.component, Heavy);
    scene.Remove(scene.component, cue);
    CHECK(scene.FrameTook({11, -2, 13}));
    CHECK(logs.Took(0));
}

// 읽던 판을 또 저장하면 마지막 것만 쓴다.
TEST(AbilityCueRefresh_UsesTheLastOfTwoSaves) {
    SavedCue middle({.mark = 11});
    SavedCue last({.mark = 21});
    CueRefreshScene scene;
    AbilityLogs logs;
    middle.Save(scene, MainCue);
    REQUIRE(scene.world.Frame());
    last.Refresh(scene, MainCue);
    last.Refresh(scene, OtherCue);
    CHECK(scene.Plays(Heavy, {21}) && logs.Took(0));
}

TEST(AbilityCueRefresh_FollowsAChangedTag) {
    SavedCue next({.tag = Light, .mark = 11});
    CueRefreshScene scene;
    AbilityLogs logs;
    CHECK(scene.Plays(Light, {OtherMark}));
    next.Refresh(scene, MainCue);
    CHECK(scene.Plays(Light, {11}));
    CHECK(scene.Plays(Heavy, {OtherMark}) && logs.Took(0));
}

// 태그가 겹치면 처음 읽을 때와 같이 앞선 것을 쓰고 알린다. 다시 갈라지면 둘 다 쓴다.
TEST(AbilityCueRefresh_TellsWhenTagsBecomeShared) {
    SavedCue shared({.otherTag = Heavy});
    SavedCue apart({});
    CueRefreshScene scene;
    AbilityLogs logs;
    shared.Refresh(scene, OtherCue);
    CHECK(logs.Took(1, 0, "answer to the same tag"));
    CHECK(scene.Plays(Heavy, {1}) && scene.Plays(Attack, {}));
    apart.Refresh(scene, OtherCue);
    CHECK(scene.Plays(Heavy, {1}) && scene.Plays(Attack, {OtherMark}));
    CHECK(logs.Took(0));
}

TEST(AbilityCueRefresh_BrokenVersionKeepsTheOldOne) {
    SavedCue broken({.isBroken = true});
    SavedCue next({.mark = 11});
    CueRefreshScene scene;
    AbilityLogs logs;
    broken.Refresh(scene, MainCue);
    // 연출의 잘못 하나와 새 판을 쓰지 못한다는 것이다.
    CHECK(logs.Took(2, 0, "previous version stays"));
    CHECK(scene.Plays(Heavy, {1}));
    // 바뀐 것이 없으면 다시 읽지 않는다.
    scene.Settle();
    CHECK(logs.Took(0));

    // 무엇이든 저장하면 다시 해 본다.
    next.Refresh(scene, OtherCue);
    CHECK(logs.Took(2, 0, "previous version stays"));
    next.Refresh(scene, MainCue);
    CHECK(scene.Plays(Heavy, {11}) && logs.Took(0));
}

// 처음부터 쓸 수 없던 연출도 고쳐 저장하면 낸다.
TEST(AbilityCueRefresh_PlaysACueFixedLater) {
    SavedCue next({.mark = 11});
    AbilityLogs logs;
    CueRefreshScene scene({.isBroken = true});
    CHECK(logs.Took(1, 0, "cannot be used"));
    CHECK(scene.Plays(Heavy, {OtherMark}));
    next.Refresh(scene, MainCue);
    CHECK(scene.Plays(Heavy, {11}) && logs.Took(0));
}

// 이펙트나 소리만 저장해도 새것을 낸다. 읽는 동안은 옛것이고 기다리지 않는다.
TEST(AbilityCueRefresh_FollowsTheAssetsOfACue) {
    SavedCue next({.mark = 11, .needs = First});
    CueRefreshScene scene({.needs = First});
    AbilityLogs logs;
    scene.ReadAssets();
    const ObjectHandle old = scene.loaded;
    CHECK(!old.IsNull());
    next.Save(scene, First);
    CHECK(scene.Plays(Heavy, {1}) && scene.loaded == old);
    scene.Settle();
    CHECK(scene.Plays(Heavy, {1}) && !scene.loaded.IsNull() && scene.loaded != old);
    CHECK(logs.Took(0));
}

// 새 판이 다른 에셋을 쓰면 그것까지 읽은 뒤에 함께 바뀐다. 어느 때 내도 쓸 에셋이 있다.
TEST(AbilityCueRefresh_ChangesTogetherWithItsAssets) {
    constexpr usize MaxSteps = 100;
    SavedCue next({.mark = 11, .needs = Second});
    CueRefreshScene scene({.needs = First});
    AbilityLogs logs;
    scene.ReadAssets();
    next.Save(scene, MainCue);
    usize step = 0;
    for (; step < MaxSteps; ++step) {
        scene.Execute(scene.component, Heavy);
        REQUIRE(scene.world.Frame() && scene.marks.Size() == 1);
        CHECK(!scene.loaded.IsNull());
        if (scene.Took({11})) {
            break;
        }

        scene.Step();
    }

    CHECK(step > 1 && step < MaxSteps && logs.Took(0));
}

TEST(AbilityCueRefresh_KeepsTheOldVersionWhenItsAssetsAreBroken) {
    SavedCue next({.mark = 11, .needs = Second});
    CueRefreshScene scene({.needs = First});
    AbilityLogs logs;
    scene.ReadAssets();
    // 저장하면 files가 늘어 참조가 끊긴다.
    scene.cooked.io.files[Second - 1].completeError = ErrorCode::NotFound;
    next.Refresh(scene, MainCue);
    CHECK(logs.Took(2, 0, "previous version stays"));
    CHECK(scene.Plays(Heavy, {1}) && !scene.loaded.IsNull());

    scene.cooked.io.files[Second - 1].completeError = ErrorCode::None;
    next.Refresh(scene, OtherCue);
    CHECK(scene.Plays(Heavy, {11}) && !scene.loaded.IsNull() && logs.Took(0));
}

// 처음 쓸 때 읽지 못한 에셋도 저장하면 다시 읽는다.
TEST(AbilityCueRefresh_ReadsBrokenAssetsAgain) {
    SavedCue next({.needs = First});
    CueRefreshScene scene({.needs = First});
    AbilityLogs logs;
    scene.cooked.io.files[First - 1].completeError = ErrorCode::NotFound;
    scene.ReadAssets();
    CHECK(scene.loaded.IsNull() && logs.Took(1, 0, "The assets of ability cue"));
    scene.cooked.io.files[First - 1].completeError = ErrorCode::None;
    next.Refresh(scene, First);
    CHECK(scene.Plays(Heavy, {1}) && !scene.loaded.IsNull() && logs.Took(0));
}

// 앞서 끝난 저장은 읽지 못한 에셋을 다시 읽을 까닭이 아니다.
TEST(AbilityCueRefresh_ReadsBrokenAssetsOnce) {
    SavedCue next({.needs = First});
    CueRefreshScene scene({.needs = First});
    AbilityLogs logs;
    next.Refresh(scene, OtherCue);
    scene.cooked.io.files[First - 1].completeError = ErrorCode::NotFound;
    scene.ReadAssets();
    REQUIRE(scene.world.Frame());
    scene.Settle();
    CHECK(scene.loaded.IsNull() && logs.Took(1, 0, "The assets of ability cue"));
}

// 다른 에셋의 쿠킹이 끝나지 않아 저장도 끝나지 않은 동안 옛 이펙트를 받았으면, 끝난 뒤 새것으로
// 바꾼다.
TEST(AbilityCueRefresh_FollowsASaveBehindASlowCook) {
    constexpr usize MaxSteps = 100;
    const AssetId effect = asset_test::FixedId(PackageOf(First));
    const AssetId slow = asset_test::FixedId(PackageOf(Second));
    SavedCue next({.mark = 11, .needs = First});
    CueRefreshScene scene({.needs = First});
    AbilityLogs logs;
    AssetManager& manager = *scene.cooked.manager;
    const auto request = [&](AssetId asset) noexcept {
        AssetRequest wanted;
        wanted.id = asset;
        wanted.expectedType = TypeIdOf<AbilityEffect>();
        return manager.RequestAsset(wanted);
    };
    const auto kept = request(effect);
    scene.Settle();
    const auto old = manager.FindLoadedObject(effect, StringView());
    REQUIRE(kept && old);
    scene.cooked.preparer.held = slow;
    const auto cooking = request(slow);
    REQUIRE(cooking);

    scene.Execute(scene.component, Heavy);
    REQUIRE(scene.world.Frame() && scene.marks.IsEmpty());
    next.Save(scene, First);
    CHECK(manager.PendingRefreshes() == 1 && manager.AssetRevision(effect) == 1);
    for (usize step = 0; step < MaxSteps && scene.marks.IsEmpty(); ++step) {
        scene.Step();
        REQUIRE(scene.world.Frame());
    }

    CHECK(scene.Took({1}) && scene.loaded == old.Value());
    CHECK(manager.PendingRefreshes() == 1);
    scene.cooked.preparer.held = AssetId{};
    scene.Settle();
    REQUIRE(scene.world.Frame());
    scene.Settle();
    CHECK(manager.PendingRefreshes() == 0 && scene.Plays(Heavy, {1}));
    CHECK(!scene.loaded.IsNull() && !(scene.loaded == old.Value()) && logs.Took(0));
}

// 처음 쓰는 에셋을 읽는 동안 저장해도 불러오는 화면이 끝나고 새 판을 낸다.
TEST(AbilityCueRefresh_FollowsASaveWhileReadingAssets) {
    SavedCue next({.mark = 11, .needs = Second});
    CueRefreshScene scene({.needs = First});
    AbilityLogs logs;
    CHECK(scene.Plays(Heavy, {}) && scene.Cues().IsLoadingCues());
    next.Save(scene, MainCue);
    next.Save(scene, First);
    // 앞의 것은 둘 가운데 먼저 다 읽은 판으로 낸다.
    for (usize round = 0; round < 3; ++round) {
        REQUIRE(scene.world.Frame());
        scene.Settle();
    }

    CHECK(scene.marks.Size() == 1 && !scene.Cues().IsLoadingCues());
    scene.marks.Clear();
    CHECK(scene.Plays(Heavy, {11}) && !scene.loaded.IsNull() && logs.Took(0));
}

TEST(AbilityCueRefresh_ReadsWhilePaused) {
    SavedCue next({.mark = 11});
    CueRefreshScene scene;
    scene.world.world->SetPaused(true);
    next.Refresh(scene, MainCue);
    CHECK(scene.Plays(Heavy, {}));
    scene.world.world->SetPaused(false);
    CHECK(scene.FrameTook({11}));
}

// 내용이 바뀌지 않는 게임은 사본을 만든 뒤 에셋을 놓는다.
TEST(AbilityCueRefresh_HoldsAssetsOnlyWhenTheyCanChange) {
    {
        CueRefreshScene game({}, false);
        // 놓은 lease는 다음 Pump에 센다.
        game.Settle();
        CHECK(game.LiveLeases() == 0);
        CHECK(game.Plays(Heavy, {1}));
    }

    CueRefreshScene editor;
    CHECK(editor.LiveLeases() == 2);
}

// 어디서 할당에 실패해도 옛 판이나 새 판을 내고, 다시 저장하면 새 판이다.
TEST(AbilityCueRefresh_SurvivesOutOfMemory) {
    constexpr usize MaxAttempts = 200;
    SavedCue next({.tag = Light, .mark = 11, .needs = Second});
    usize attempt = 1;
    bool isCovered = false;
    for (; attempt < MaxAttempts && !isCovered; ++attempt) {
        CueRefreshScene scene({.needs = First});
        AbilityLogs logs;
        scene.ReadAssets();
        next.Save(scene, MainCue);
        scene.world.memory.FailOnAttempt(attempt);
        const bool ticked = scene.world.Frame();
        scene.Settle();
        isCovered = scene.world.memory.Attempts() < attempt;
        scene.world.memory.DisableFailure();
        REQUIRE(ticked);
        scene.Execute(scene.component, Heavy);
        REQUIRE(scene.world.Frame() && scene.marks.Size() == 1);
        CHECK(scene.marks[0] == 1 || scene.marks[0] == OtherMark);
        scene.marks.Clear();

        next.Refresh(scene, OtherCue);
        next.Refresh(scene, OtherCue);
        CHECK(scene.Plays(Light, {11}) && !scene.loaded.IsNull());
        CHECK(scene.Plays(Heavy, {OtherMark}));
    }

    CHECK(attempt > 5 && isCovered);
}

} // namespace ability_cue_refresh_tests_file

} // namespace rocks::test
