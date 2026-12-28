#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/NameText.h>
#include <IkRig/IkRig.generated.h>
#include <Object/ConstructionContext.h>
#include <PoseRetarget/AlignPoleStepDefinition.generated.h>
#include <PoseRetarget/BlendToSourceGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.h>
#include <PoseRetarget/FloorGoalStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/OffsetGoalStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetEdit.h>
#include <PoseRetarget/RetargetChainEdit.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.h>
#include <PoseRetarget/ScaleGoalStepDefinition.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.generated.h>
#include <PoseRetarget/WeaponGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 리타깃 에셋을 고치는 함수의 시험이다(Docs/Design/PoseRetarget 5.1·5.6절).
namespace rocks {

namespace pose_retarget_edit_tests_file {

using namespace retarget_test;
using pose_retarget_fixture::TestLiftStepDefinition;
using All = AllRetargetSteps;
using Match = RetargetChainMatch;
using MapRows = RetargetChainMapRows;
using NameList = std::initializer_list<StringView>;

// 기본 생성할 수 없고 옮기기만 되는 줄이다.
struct ListRow {
    explicit ListRow(Allocator& allocator) noexcept : values(allocator) {
    }

    Name chain;
    Array<int32> values;
};

// 에셋 하나를 고치는 시험의 장면이다. 두 rig에는 spine, head, arm_l, arm_r, leg_l, leg_r가 있고
// 대상의 팔다리에는 목표가 있다.
class EditScene : public RetargetProfileScene {
public:
    // side의 rig의 사슬을 names로 바꾼다.
    void SetChains(RetargetSide side, NameList names) noexcept {
        Array<IkRigChain>& chains = Rig(side).chains;
        chains.Clear();
        for (const StringView name : names) {
            IkRigChain chain;
            chain.name = Intern(name);
            ready = ready && chains.TryPushBack(chain).IsOk();
        }
    }

    void SetMap(std::initializer_list<StringView[2]> rows) noexcept {
        Array<RetargetChainMap>& map = Retarget().chainMap;
        map.Clear();
        for (const auto& row : rows) {
            ready = ready && map.TryPushBack({Intern(row[0]), Intern(row[1])}).IsOk();
        }
    }

    // 짝이 rows(대상, 원본)와 차례까지 같은지다.
    bool HasMap(std::initializer_list<StringView[2]> rows) noexcept {
        const Array<RetargetChainMap>& map = Retarget().chainMap;
        usize index = 0;
        for (const auto& row : rows) {
            // 저장하는 글자도 rig와 같아야 한다.
            if (index >= map.Size() || !IsSameNameText(map[index].targetChain, Intern(row[0])) ||
                !IsSameNameText(map[index].sourceChain, Intern(row[1]))) {
                return false;
            }

            ++index;
        }

        return index == map.Size();
    }

    ErrorCode Map(Match match, MapRows rows) noexcept {
        auto mapped = MapRetargetChains(registry, access, Asset(), match, rows);
        return mapped ? ErrorCode::None : mapped.Error();
    }

    ErrorCode FillAll() noexcept {
        auto filled = FillRetargetSteps(registry, access, Asset());
        return filled ? ErrorCode::None : filled.Error();
    }

    ErrorCode Fill(ObjectHandle step) noexcept {
        auto filled = FillRetargetStep(registry, access, Asset(), step);
        return filled ? ErrorCode::None : filled.Error();
    }

    ErrorCode Rename(RetargetSide side, StringView from, StringView to) noexcept {
        auto renamed =
            RenameRetargetChain(registry, access, Asset(), side, Intern(from), Intern(to));
        return renamed ? ErrorCode::None : renamed.Error();
    }

    ErrorCode RenameStep(ObjectHandle step, StringView to) noexcept {
        auto renamed = RenameRetargetStep(registry, access, Asset(), step, Intern(to));
        return renamed ? ErrorCode::None : renamed.Error();
    }

    ErrorCode RemoveOverrides(ObjectHandle step) noexcept {
        auto removed = RemoveRetargetStepOverrides(registry, access, Asset(), step);
        return removed ? ErrorCode::None : removed.Error();
    }

    // profile에 값을 적은 step의 이름이 names와 차례까지 같은지다.
    bool Changes(uint32 profile, NameList names) noexcept {
        const Array<RetargetOverride>& overrides = Profile(profile).overrides;
        usize index = 0;
        for (const StringView name : names) {
            if (index >= overrides.Size() || overrides[index].step != Intern(name)) {
                return false;
            }

            ++index;
        }

        return index == overrides.Size();
    }

    // 목록의 사슬이 names와 차례까지 같은지다.
    template <class T>
    bool HasRows(const Array<T>& rows, NameList names) noexcept {
        usize index = 0;
        for (const StringView name : names) {
            if (index >= rows.Size() || rows[index].chain != Intern(name)) {
                return false;
            }

            ++index;
        }

        return index == rows.Size();
    }

    bool IsStepName(StringView base, StringView expected) noexcept {
        auto name = UniqueRetargetStepName(registry, access, Asset(), base);
        return name && name.Value() == Intern(expected);
    }
};

// scene의 타입과 이름을 쓰는 다른 Registry다. 할당이 실패하거나 이름 저장소가 없는 때를 본다.
class OtherRegistry {
public:
    OtherRegistry(EditScene& scene, NamePool* names) noexcept
        : scene_(scene), allocator(scene.env.allocator) {
        RegistryOptions options;
        options.names = names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made =
            UniquePtr<ObjectRegistry>::TryMake(scene.env.allocator, allocator, scene.env.types,
                                               ContextId{0x505245444954ull, 1}, options);
        ready = made.IsOk();
        if (ready) {
            registry = Move(made.Value());
        }
    }

    // 새 패키지의 T다. 이 객체가 사라질 때까지 산다.
    template <class T>
    ObjectHandle Add() noexcept {
        ConstructionContext transaction(*registry, registry->OwnerAccess());
        auto package = NewPackage(transaction, asset_test::FixedId(FirstAsset + ++count_),
                                  PackageKind::Editor);
        if (!package) {
            ready = false;
            return {};
        }

        auto asset = NewRepresentativeAsset(transaction, package.Value(), GeneratedType<T>::Id());
        auto root = transaction.Commit();
        ready = ready && asset && root && roots_.TryPushBack(Move(root.Value())).IsOk();
        return ready ? asset.Value() : ObjectHandle{};
    }

    // 두 rig와, scene의 짝을 쓰는 리타깃 에셋이다.
    ObjectHandle AddRetarget() noexcept {
        const ObjectHandle retarget = Add<PoseRetarget>();
        PoseRetarget* const data = asset_test::Pointer<PoseRetarget>(*registry, retarget);
        if (data == nullptr) {
            ready = false;
            return {};
        }

        LinkRig(retarget, data->sourceRig, scene_.Rig(RetargetSide::Source));
        LinkRig(retarget, data->targetRig, scene_.Rig(RetargetSide::Target));
        ready = ready && data->chainMap.TryAppend(scene_.Retarget().chainMap.View()).IsOk();
        return retarget;
    }

    PoseRetarget& Retarget(ObjectHandle handle) noexcept {
        return *asset_test::Pointer<PoseRetarget>(*registry, handle);
    }

private:
    static constexpr uint64 FirstAsset = 0x505300;

    void LinkRig(ObjectHandle retarget, ObjectRef<IkRig>& field, const IkRig& from) noexcept {
        const ObjectHandle handle = Add<IkRig>();
        IkRig* const rig = asset_test::Pointer<IkRig>(*registry, handle);
        ready =
            ready && rig != nullptr && rig->chains.TryAppend(from.chains.View()).IsOk() &&
            rig->goals.TryAppend(from.goals.View()).IsOk() &&
            asset_test::WithBorrow<PoseRetarget>(*registry, retarget, [&](PoseRetarget&) noexcept {
                return registry->SetReference(registry->OwnerAccess(), retarget, field, handle)
                    .IsOk();
            });
    }

    EditScene& scene_;
    uint64 count_ = 0;

public:
    test::NFailAllocator allocator;
    UniquePtr<ObjectRegistry> registry;
    bool ready = false;

private:
    Array<RootRef<Object>> roots_{scene_.env.allocator};
};

// 모든 step의 목록을 비운다.
void ClearRows(const All& steps) noexcept {
    steps.chains->settings.chains.Clear();
    steps.stretch->settings.chains.Clear();
    steps.pole->settings.chains.Clear();
    steps.ik->settings.chains.Clear();
    steps.goal->settings.chains.Clear();
    steps.blend->settings.chains.Clear();
    steps.offset->settings.chains.Clear();
    steps.scale->settings.chains.Clear();
    steps.stride->settings.chains.Clear();
    steps.plant->settings.chains.Clear();
    steps.floor->settings.chains.Clear();
    steps.floor->settings.toes.Clear();
}

} // namespace pose_retarget_edit_tests_file

using namespace pose_retarget_edit_tests_file;

TEST(PoseRetargetEdit_MapsChainsOfTheSameName) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"Tail", "ARM_L", "leg"});
    scene.SetChains(RetargetSide::Target, {"arm_l", "leg_l", "tail"});
    scene.SetMap({{"leg_l", "leg"}});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SameName, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"arm_l", "ARM_L"}, {"leg_l", "leg"}, {"tail", "Tail"}})));

    // 모든 줄을 정하면 이름이 같은 것이 없는 줄은 빈다.
    CHECK(scene.Map(Match::SameName, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"arm_l", "ARM_L"}, {"leg_l", ""}, {"tail", "Tail"}})));
}

TEST(PoseRetargetEdit_MapsChainsOfSimilarNames) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"Spine", "LeftArm", "RightArm", "LeftLeg", "RightLeg"});
    scene.SetChains(RetargetSide::Target, {"rightleg_ik", "leftarm", "spine_01", "RightArmTwist"});
    scene.SetMap({});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"rightleg_ik", "RightLeg"},
                         {"leftarm", "LeftArm"},
                         {"spine_01", "Spine"},
                         {"RightArmTwist", "RightArm"}})));
}

// 대소문자를 가리면 leftarm이 더 비슷하다.
TEST(PoseRetargetEdit_ComparesSimilarNamesWithoutCase) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"leftarm", "LEFTLEG_IK"});
    scene.SetChains(RetargetSide::Target, {"leftleg"});
    scene.SetMap({});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"leftleg", "LEFTLEG_IK"}})));
}

TEST(PoseRetargetEdit_TakesTheFirstOfEquallySimilarNames) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"arm_b", "arm_c", "arm_d"});
    scene.SetChains(RetargetSide::Target, {"arm_a"});
    scene.SetMap({});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"arm_a", "arm_b"}})));
}

// 거리가 길이의 합의 0.8배인 짝은 없다. 같은 길이의 다른 이름도 0.5다. 그래서 문턱은 길이가 많이
// 다를 때만 걸린다: 1 − 9 / 11 = 0.18, 1 − 7 / 9 = 0.22.
TEST(PoseRetargetEdit_SkipsNamesThatAreNotSimilar) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"abcdefghij"});
    scene.SetChains(RetargetSide::Target, {"a", "x", "abc"});
    scene.SetMap({{"x", "abcdefghij"}});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"a", ""}, {"x", "abcdefghij"}, {"abc", "abcdefghij"}})));

    scene.SetChains(RetargetSide::Source, {"abcdefgh"});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"a", "abcdefgh"}, {"x", ""}, {"abc", "abcdefgh"}})));
}

// 비슷한 것이 없으면 손으로 고른 짝을 둔다. 원본 rig에 없는 짝은 지운다.
TEST(PoseRetargetEdit_KeepsThePairWhenNothingIsSimilar) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"abcdefghij", "klmnopqrst"});
    scene.SetChains(RetargetSide::Target, {"x", "y"});
    scene.SetMap({{"y", "gone"}, {"x", "klmnopqrst"}});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"x", "klmnopqrst"}, {"y", ""}})));
}

// 모든 줄을 정할 때는 이미 있는 짝도 더 비슷한 것으로 바꾼다.
TEST(PoseRetargetEdit_ReplacesPairsWithMoreSimilarNames) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"LeftArm", "RightArm"});
    scene.SetChains(RetargetSide::Target, {"left_arm", "right_arm"});
    scene.SetMap({{"left_arm", "RightArm"}, {"right_arm", "LeftArm"}});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"left_arm", "RightArm"}, {"right_arm", "LeftArm"}})));
    CHECK(scene.Map(Match::SimilarName, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"left_arm", "LeftArm"}, {"right_arm", "RightArm"}})));
}

TEST(PoseRetargetEdit_MatchesTheRowsToTheRig) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"arm", "leg", "arm"});
    scene.SetChains(RetargetSide::Target, {"head", "arm", "", "leg", "ARM"});
    scene.SetMap({{"leg", "gone"}, {"tail", "leg"}, {"arm", "leg"}, {"", "arm"}, {"arm", "arm"}});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::None, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"head", ""}, {"arm", "leg"}, {"leg", ""}})));

    CHECK(scene.Map(Match::None, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"head", ""}, {"arm", ""}, {"leg", ""}})));
}

TEST(PoseRetargetEdit_MapNeedsBothRigs) {
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        EditScene scene;
        scene.SetMap({{"tail", "gone"}});
        scene.SetRig(side, {});
        REQUIRE(scene.ready);
        CHECK(scene.Map(Match::SameName, MapRows::All) == ErrorCode::NotReady);
        CHECK((scene.HasMap({{"tail", "gone"}})));
    }
}

TEST(PoseRetargetEdit_KeepsTheAssetWhenARigCannotBeRead) {
    for (const usize package :
         {RetargetAssetScene::SourcePackage, RetargetAssetScene::TargetPackage}) {
        EditScene scene;
        const All steps(scene);
        REQUIRE(steps.ready);
        scene.SetMap({{"spine", "gone"}});
        REQUIRE(scene.registry.Discard(scene.access, scene.packages[package].Handle()));
        CHECK(scene.Map(Match::SameName, MapRows::All) != ErrorCode::None);
        CHECK((scene.HasMap({{"spine", "gone"}})));
        if (package == RetargetAssetScene::TargetPackage) {
            CHECK(scene.FillAll() == ErrorCode::None);
            CHECK((scene.HasRows(steps.chains->settings.chains,
                                 {"spine", "arm_l", "arm_r", "leg_l", "leg_r"})));
        }
    }
}

// 저장하느라 읽는 중에는 고치지 않는다. 빈 step처럼 건너뛰면 반만 고친 에셋이 남는다.
TEST(PoseRetargetEdit_WaitsWhileTheAssetIsBeingSaved) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    {
        auto pin = scene.registry.PinForEncode(scene.access, scene.Asset());
        REQUIRE(pin.IsOk());
        CHECK(scene.Map(Match::SameName, MapRows::All) == ErrorCode::Busy);
        CHECK(scene.FillAll() == ErrorCode::Busy);
        CHECK(scene.Rename(RetargetSide::Target, "spine", "back") == ErrorCode::Busy);
        CHECK(scene.IsStepName("New", "New"));
    }

    for (const ObjectHandle step :
         {scene.StepHandle(All::Ik), steps.ik->goalSteps.View()[All::Offset]}) {
        auto pin = scene.registry.PinForEncode(scene.access, step);
        REQUIRE(pin.IsOk());
        CHECK(scene.FillAll() == ErrorCode::Busy);
        CHECK(scene.Rename(RetargetSide::Target, "spine", "back") == ErrorCode::Busy);
    }

    CHECK(scene.FillAll() == ErrorCode::None);
}

// 되돌리기와 저장이 바뀐 것을 안다.
TEST(PoseRetargetEdit_MarksWhatItChanges) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    const ObjectHandle offset = steps.ik->goalSteps.View()[All::Offset];
    const auto stamp = [&](ObjectHandle handle) noexcept {
        auto made = scene.registry.MutationStamp(scene.access, handle);
        return made ? made.Value() : 0;
    };
    const uint64 asset = stamp(scene.Asset());
    const uint64 step = stamp(offset);
    CHECK(scene.IsStepName("New", "New"));
    CHECK(stamp(scene.Asset()) == asset);
    CHECK(stamp(offset) == step);
    CHECK(scene.Map(Match::SameName, MapRows::All) == ErrorCode::None);
    CHECK(stamp(scene.Asset()) != asset);
    CHECK(stamp(offset) == step);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK(stamp(offset) != step);
}

TEST(PoseRetargetEdit_RefusesOtherObjects) {
    EditScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle rig = scene.assets[RetargetAssetScene::SourcePackage];
    CHECK(!MapRetargetChains(scene.registry, scene.access, rig, Match::None, MapRows::All));
    CHECK(!FillRetargetSteps(scene.registry, scene.access, rig));
    CHECK(!FillRetargetStep(scene.registry, scene.access, rig, {}));
    CHECK(!AddDefaultRetargetSteps(scene.registry, scene.access, rig));
    CHECK(!UniqueRetargetStepName(scene.registry, scene.access, rig, "IK"));
    CHECK(!RenameRetargetChain(scene.registry, scene.access, rig, RetargetSide::Source,
                               scene.Intern("a"), scene.Intern("b")));
    CHECK(!RenameRetargetStep(scene.registry, scene.access, rig, rig, scene.Intern("a")));
    CHECK(!RemoveRetargetStepOverrides(scene.registry, scene.access, rig, rig));
}

TEST(PoseRetargetEdit_FillsEveryStep) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    // 오른팔은 목표가 있지만 짝이 없다.
    scene.SetMap({{"spine", "spine"}, {"arm_l", "arm_l"}, {"leg_l", "leg_l"}, {"leg_r", "arm_r"}});
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);

    const NameList all = {"spine", "head", "arm_l", "arm_r", "leg_l", "leg_r"};
    CHECK(scene.HasRows(steps.chains->settings.chains, all));
    CHECK(scene.HasRows(steps.stretch->settings.chains, all));
    CHECK(scene.HasRows(steps.pole->settings.chains, all));

    const NameList withGoal = {"arm_l", "arm_r", "leg_l", "leg_r"};
    CHECK(scene.HasRows(steps.ik->settings.chains, withGoal));
    CHECK(scene.HasRows(steps.blend->settings.chains, withGoal));
    CHECK(scene.HasRows(steps.offset->settings.chains, withGoal));
    CHECK(scene.HasRows(steps.scale->settings.chains, withGoal));
    CHECK(scene.HasRows(steps.floor->settings.chains, withGoal));
    CHECK(steps.floor->settings.toes.IsEmpty());

    const NameList mapped = {"arm_l", "leg_l", "leg_r"};
    CHECK(scene.HasRows(steps.goal->settings.chains, mapped));
    CHECK(scene.HasRows(steps.stride->settings.chains, mapped));
    CHECK(scene.HasRows(steps.plant->settings.chains, mapped));
    CHECK(scene.Issues().IsEmpty());

    // 짝이 없는 사슬의 줄은 연결할 때 알린다. UE와 같다.
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    const auto binding = scene.BindTo(made);
    REQUIRE(binding.Get() != nullptr);
    usize unmapped = 0;
    for (const RetargetBindIssue& issue : binding->Issues()) {
        if (issue.kind == RetargetBindIssue::Kind::ChainWithoutGoal) {
            CHECK(issue.name == scene.Intern("arm_r"));
            ++unmapped;
        }
    }

    CHECK(unmapped == 5);
}

// 원본 rig에 없는 사슬과 지은 짝은 짝이 아니다. 원본 rig를 고르지 않았으면 적힌 대로 믿는다.
TEST(PoseRetargetEdit_IgnoresPairsWithMissingSources) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.SetMap({{"arm_l", "gone"}, {"leg_l", "leg_l"}});
    REQUIRE(scene.ready);
    ClearRows(steps);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK((scene.HasRows(steps.goal->settings.chains, {"leg_l"})));

    ClearRows(steps);
    scene.SetRig(RetargetSide::Source, {});
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK((scene.HasRows(steps.goal->settings.chains, {"arm_l", "leg_l"})));
}

TEST(PoseRetargetEdit_KeepsTheRowsThatFit) {
    EditScene scene;
    auto* const chains = scene.AddStep<ChainRetargetStepDefinition>();
    REQUIRE(scene.ready);
    Array<RetargetChainSettings>& rows = chains->settings.chains;
    float alpha = 0.0f;
    for (const StringView name : {"leg_l", "tail", "spine", "", "LEG_L"}) {
        RetargetChainSettings row;
        row.chain = scene.Intern(name);
        row.rotationAlpha = alpha += 0.1f;
        REQUIRE(rows.TryPushBack(row).IsOk());
    }

    CHECK(scene.FillAll() == ErrorCode::None);
    REQUIRE((scene.HasRows(rows, {"leg_l", "spine", "head", "arm_l", "arm_r", "leg_r"})));
    CHECK(rows[0].rotationAlpha == 0.1f);
    CHECK(rows[1].rotationAlpha == 0.1f + 0.1f + 0.1f);
    CHECK(rows[2].rotationAlpha == RetargetChainSettings{}.rotationAlpha);
}

// 고르지 않았거나 읽지 못하는 rig 때문에 설정을 잃지 않는다.
TEST(PoseRetargetEdit_KeepsTheRowsWithoutARig) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.SetRig(RetargetSide::Target, {});
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK((scene.HasRows(steps.chains->settings.chains,
                         {"spine", "arm_l", "arm_r", "leg_l", "leg_r"})));
    CHECK((scene.HasRows(steps.ik->settings.chains, {"arm_r"})));

    // 목표가 하나도 없는 rig도 같다. 목표가 필요 없는 목록은 맞춘다.
    scene.SetRig(RetargetSide::Target, scene.assets[RetargetAssetScene::TargetPackage]);
    scene.SetChains(RetargetSide::Target, {"spine"});
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK((scene.HasRows(steps.chains->settings.chains, {"spine"})));
    CHECK((scene.HasRows(steps.ik->settings.chains, {"arm_r"})));
}

// 목표는 IK step의 rig에서 찾고 사슬은 대상 rig에서 찾는다.
TEST(PoseRetargetEdit_ReadsTheGoalsOfTheStepRig) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    IkRigGoal goal;
    goal.name = scene.Intern("leg_r");
    REQUIRE(scene.Rig(RetargetSide::Source).goals.TryPushBack(goal).IsOk());
    scene.Link<IkRetargetStepDefinition>(scene.StepHandle(All::Ik), steps.ik->rig,
                                         scene.assets[RetargetAssetScene::SourcePackage]);
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK((scene.HasRows(steps.ik->settings.chains, {"leg_r"})));
    CHECK((scene.HasRows(steps.floor->settings.chains, {"leg_r"})));
    CHECK((scene.HasRows(steps.plant->settings.chains, {"leg_r"})));
    CHECK(steps.chains->settings.chains.Size() == 6);
}

TEST(PoseRetargetEdit_FillsOnlyTheGivenStep) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    CHECK(scene.Fill(scene.StepHandle(All::Chains)) == ErrorCode::None);
    CHECK(steps.chains->settings.chains.Size() == 6);
    CHECK(steps.stretch->settings.chains.IsEmpty());

    // IK step만 채우면 그 안의 목표 step은 그대로다.
    CHECK(scene.Fill(scene.StepHandle(All::Ik)) == ErrorCode::None);
    CHECK(steps.ik->settings.chains.Size() == 4);
    CHECK(steps.offset->settings.chains.IsEmpty());

    CHECK(scene.Fill(steps.ik->goalSteps.View()[All::Offset]) == ErrorCode::None);
    CHECK(steps.offset->settings.chains.Size() == 4);
    CHECK(steps.scale->settings.chains.IsEmpty());

    CHECK(scene.Fill({}) == ErrorCode::NotFound);
    CHECK(scene.Fill(scene.Asset()) == ErrorCode::NotFound);
}

TEST(PoseRetargetEdit_FillsStepsThatAreOff) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    steps.ik->isEnabled = false;
    steps.floor->isEnabled = false;
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK(steps.ik->settings.chains.Size() == 4);
    CHECK(steps.floor->settings.chains.Size() == 4);
}

// 빈 칸과 읽지 못하는 step이 앞에 있어도 뒤의 것을 채운다.
TEST(PoseRetargetEdit_SkipsStepsThatCannotBeRead) {
    EditScene scene;
    scene.AddStepHandle({});
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    scene.AddGoalStepHandle(1, {});
    auto* const floor = scene.AddGoalStep<FloorGoalStepDefinition>(1);
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK(ik->settings.chains.Size() == 4);
    CHECK(floor->settings.chains.Size() == 4);
}

TEST(PoseRetargetEdit_SkipsDestroyedSteps) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    const ObjectHandle chains = scene.StepHandle(All::Chains);
    const ObjectHandle offset = steps.ik->goalSteps.View()[All::Offset];
    REQUIRE(scene.registry.Discard(scene.access, chains));
    REQUIRE(scene.registry.Discard(scene.access, offset));
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK(steps.ik->settings.chains.Size() == 4);
    CHECK(steps.floor->settings.chains.Size() == 4);
    CHECK(scene.Fill(chains) == ErrorCode::NotFound);
    CHECK(scene.Fill(offset) == ErrorCode::NotFound);
}

// IK step의 rig를 읽지 못하면 목표를 모른다. 목록은 그대로다.
TEST(PoseRetargetEdit_KeepsTheRowsWhenTheStepRigCannotBeRead) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.Link<IkRetargetStepDefinition>(scene.StepHandle(All::Ik), steps.ik->rig,
                                         scene.assets[RetargetAssetScene::SourcePackage]);
    REQUIRE(scene.ready);
    REQUIRE(scene.registry.Discard(scene.access,
                                   scene.packages[RetargetAssetScene::SourcePackage].Handle()));
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK((scene.HasRows(steps.ik->settings.chains, {"arm_r"})));
    CHECK(steps.chains->settings.chains.Size() == 6);
}

TEST(PoseRetargetEdit_FillsTheBonesOfANewWeaponStep) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    WeaponGoalStepSettings& weapon = steps.weapon->settings;
    const ObjectHandle step = steps.ik->goalSteps.View()[All::Weapon];
    // 있던 step의 본은 일부러 비운 것이다.
    weapon = {};
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK(weapon.leftHandBone == Name{});
    CHECK(weapon.ikHandGunBone == Name{});

    CHECK(scene.Fill(step) == ErrorCode::None);
    CHECK(weapon.leftHandBone == scene.Intern("hand_l"));
    CHECK(weapon.rightHandBone == scene.Intern("hand_r"));
    CHECK(weapon.ikHandGunBone == scene.Intern("ik_hand_gun"));
    CHECK(weapon.leftIkHandBone == scene.Intern("ik_hand_l"));
    CHECK(weapon.rightIkHandBone == scene.Intern("ik_hand_r"));
    CHECK(weapon.leftWeaponBone == scene.Intern("weapon_l"));
    CHECK(weapon.rightWeaponBone == scene.Intern("weapon_r"));
    CHECK(weapon.leftHandAttachBone == scene.Intern("hand_attach_l"));
    CHECK(weapon.rightHandAttachBone == scene.Intern("hand_attach_r"));

    // 하나라도 적었으면 나머지는 그대로다.
    weapon = {};
    weapon.rightHandAttachBone = scene.Intern("prop");
    CHECK(scene.Fill(step) == ErrorCode::None);
    CHECK(weapon.rightHandAttachBone == scene.Intern("prop"));
    CHECK(weapon.leftHandBone == Name{});

    // 이름을 바꿀 때는 채우지 않는다.
    weapon = {};
    CHECK(scene.Rename(RetargetSide::Target, "spine", "back") == ErrorCode::None);
    CHECK(weapon.leftHandBone == Name{});

    // 본의 이름은 rig에서 오지 않는다.
    scene.SetRig(RetargetSide::Target, {});
    REQUIRE(scene.ready);
    CHECK(scene.Fill(step) == ErrorCode::None);
    CHECK(weapon.leftHandBone == scene.Intern("hand_l"));
}

TEST(PoseRetargetEdit_RenamesTargetChainsEverywhere) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    lift->settings.sourceChain = scene.Intern("leg_l");
    lift->bone = scene.Intern("head");
    // 원래 있던 다섯 줄 가운데 넷째다.
    RetargetChainSettings& leg = steps.chains->settings.chains[3];
    leg.rotationAlpha = 0.25f;
    steps.stride->settings.directionChain = scene.Intern("leg_l");
    steps.chains->name = scene.Intern("Chains");
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "Chains", "arm_l", "rotationAlpha", "0.5");
    scene.Override(profile, "Chains", "leg_l", "rotationAlpha", "0.5");
    // 전에 지운 사슬이 다른 프로필에 남긴 값이다.
    const uint32 stale = scene.AddProfile("Far");
    scene.Override(stale, "Chains", "left", "rotationAlpha", "0.1");
    scene.Override(stale, "Chains", "arm_l", "rotationAlpha", "0.1");
    REQUIRE(scene.ready);
    FloorToeSettings toe;
    toe.chain = scene.Intern("leg_l");
    toe.bone = scene.Intern("toe_l");
    REQUIRE(steps.floor->settings.toes.TryPushBack(toe).IsOk());
    for (IkRigChain& chain : scene.Rig(RetargetSide::Target).chains) {
        chain.name = chain.name == toe.chain ? scene.Intern("left") : chain.name;
    }

    CHECK(!scene.Issues().IsEmpty());
    CHECK(scene.Rename(RetargetSide::Target, "leg_l", "left") == ErrorCode::None);
    CHECK(scene.Issues().IsEmpty());
    const Name left = scene.Intern("left");
    CHECK(leg.chain == left);
    CHECK(leg.rotationAlpha == 0.25f);
    CHECK((scene.HasRows(scene.Profile(profile).overrides, {"arm_l", "left"})));
    CHECK((scene.HasRows(scene.Profile(stale).overrides, {"arm_l"})));
    CHECK(steps.stride->settings.directionChain == left);
    CHECK(steps.floor->settings.toes.View().Last().chain == left);
    CHECK((scene.HasRows(steps.ik->settings.chains, {"arm_r", "arm_l", "left", "leg_r"})));
    for (const FloorGoalSettings& row : steps.floor->settings.chains) {
        CHECK(row.chain != scene.Intern("leg_l"));
    }

    CHECK(scene.Retarget().chainMap[4].targetChain == left);
    CHECK(scene.Retarget().chainMap[4].sourceChain == scene.Intern("leg_l"));
    CHECK(lift->settings.sourceChain == scene.Intern("leg_l"));
}

TEST(PoseRetargetEdit_RenamesSourceChains) {
    EditScene scene;
    auto* const chains = scene.AddStep<ChainRetargetStepDefinition>();
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    lift->settings.sourceChain = scene.Intern("leg_l");
    chains->name = scene.Intern("Chains");
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "Chains", "leg_l", "rotationAlpha", "0.5");
    REQUIRE(scene.ready);
    CHECK(scene.Rename(RetargetSide::Source, "leg_l", "left") == ErrorCode::None);
    // 프로필은 대상의 사슬을 부른다.
    CHECK((scene.HasRows(scene.Profile(profile).overrides, {"leg_l"})));
    // 이 에셋이 쓰지 않는 사슬의 이름을 바꿀 때도 그대로다.
    CHECK(scene.Rename(RetargetSide::Target, "tail", "leg_l") == ErrorCode::None);
    CHECK((scene.HasRows(scene.Profile(profile).overrides, {"leg_l"})));
    CHECK(scene.Rename(RetargetSide::Source, "head", "leg_l") == ErrorCode::None);
    CHECK((scene.HasRows(scene.Profile(profile).overrides, {"leg_l"})));
    CHECK(scene.Retarget().chainMap[4].targetChain == scene.Intern("leg_l"));
    CHECK(scene.Retarget().chainMap[4].sourceChain == scene.Intern("left"));
    CHECK(chains->settings.chains[4].chain == scene.Intern("leg_l"));
    CHECK(lift->settings.sourceChain == scene.Intern("left"));
}

// 전에 지운 사슬의 줄이 남아 있어도 이름을 바꾼 사슬의 설정이 이긴다.
TEST(PoseRetargetEdit_RenameReplacesStaleRows) {
    EditScene scene;
    auto* const chains = scene.AddStep<ChainRetargetStepDefinition>();
    scene.AddStep<IkRetargetStepDefinition>();
    auto* const floor = scene.AddGoalStep<FloorGoalStepDefinition>(1);
    REQUIRE(scene.ready);
    scene.SetMap({{"arm", "head"}, {"spine", "spine"}, {"arm_new", "arm_l"}});
    Array<RetargetChainSettings>& rows = chains->settings.chains;
    Array<FloorToeSettings>& toes = floor->settings.toes;
    float alpha = 0.0f;
    for (const StringView name : {"arm", "spine", "arm_new", "ARM"}) {
        RetargetChainSettings row;
        row.chain = scene.Intern(name);
        row.rotationAlpha = alpha += 0.25f;
        REQUIRE(rows.TryPushBack(row).IsOk());
        FloorToeSettings toe;
        toe.chain = row.chain;
        toe.bone = scene.Intern(alpha == 0.75f ? "new" : "old");
        REQUIRE(toes.TryPushBack(toe).IsOk());
    }

    REQUIRE(scene.ready);
    // 대소문자만 바꾸면 지울 줄이 없다.
    CHECK(scene.Rename(RetargetSide::Target, "arm", "Arm") == ErrorCode::None);
    REQUIRE(rows.Size() == 4);
    CHECK(IsSameNameText(rows[0].chain, scene.Intern("Arm")));
    CHECK(toes.Size() == 4);
    CHECK((scene.HasMap({{"Arm", "head"}, {"spine", "spine"}, {"arm_new", "arm_l"}})));

    // 바꿀 줄이 없는 목록도 그대로다.
    CHECK(scene.Rename(RetargetSide::Target, "missing", "arm") == ErrorCode::None);
    CHECK(rows.Size() == 4);
    CHECK(toes.Size() == 4);

    // 원본의 이름은 대상의 줄과 상관없다. 두 줄이 같은 원본을 써도 된다.
    CHECK(scene.Rename(RetargetSide::Source, "arm_l", "head") == ErrorCode::None);
    CHECK((scene.HasMap({{"Arm", "head"}, {"spine", "spine"}, {"arm_new", "head"}})));
    CHECK(scene.Rename(RetargetSide::Source, "arm_new", "arm") == ErrorCode::None);
    CHECK(rows.Size() == 4);

    CHECK(scene.Rename(RetargetSide::Target, "arm_new", "arm") == ErrorCode::None);
    CHECK((scene.HasMap({{"spine", "spine"}, {"arm", "head"}})));
    REQUIRE((scene.HasRows(rows, {"spine", "arm"})));
    CHECK(rows[0].rotationAlpha == 0.5f);
    CHECK(rows[1].rotationAlpha == 0.75f);
    REQUIRE((scene.HasRows(toes, {"spine", "arm"})));
    CHECK(toes[1].bone == scene.Intern("new"));
}

// 사슬을 짝의 목록에서만 쓰거나 프로필에서만 써도, 전에 지운 사슬이 다른 프로필에 남긴 값을
// 지운다. 대소문자만 바꾸면 지울 값이 없다.
TEST(PoseRetargetEdit_RenameRemovesStaleOverrides) {
    for (const bool isMapped : {true, false}) {
        EditScene scene;
        REQUIRE(scene.ready);
        const uint32 used = scene.AddProfile("Near");
        const uint32 stale = scene.AddProfile("Far");
        if (isMapped) {
            scene.SetMap({{"arm", "head"}});
        } else {
            scene.Override(used, "Chains", "arm", "rotationAlpha", "0.5");
        }

        scene.Override(stale, "Chains", "left", "rotationAlpha", "0.1");
        scene.Override(stale, "Chains", "leg", "rotationAlpha", "0.1");
        REQUIRE(scene.ready);
        CHECK(scene.Rename(RetargetSide::Target, "arm", "left") == ErrorCode::None);
        CHECK((scene.HasRows(scene.Profile(stale).overrides, {"leg"})));
        CHECK(scene.Profile(used).overrides.Size() == (isMapped ? 0u : 1u));
        scene.Override(stale, "Chains", "left", "rotationAlpha", "0.2");
        REQUIRE(scene.ready);
        CHECK(scene.Rename(RetargetSide::Target, "left", "LEFT") == ErrorCode::None);
        REQUIRE((scene.HasRows(scene.Profile(stale).overrides, {"leg", "left"})));
        CHECK(IsSameNameText(scene.Profile(stale).overrides[1].chain, scene.Intern("LEFT")));
    }
}

// 이름을 맞바꾸는 세 번의 이름 바꾸기에서 아무 줄도 잃지 않는다.
TEST(PoseRetargetEdit_SwapsTwoNames) {
    EditScene scene;
    REQUIRE(scene.ready);
    scene.SetMap({{"a", "spine"}, {"b", "head"}});
    CHECK(scene.Rename(RetargetSide::Target, "a", "tmp") == ErrorCode::None);
    CHECK(scene.Rename(RetargetSide::Target, "b", "a") == ErrorCode::None);
    CHECK(scene.Rename(RetargetSide::Target, "tmp", "b") == ErrorCode::None);
    CHECK((scene.HasMap({{"b", "spine"}, {"a", "head"}})));
}

// 빈 이름을 바꾸면 비워 둔 칸이 모두 채워진다.
TEST(PoseRetargetEdit_RenameNeedsTwoNames) {
    EditScene scene;
    scene.SetMap({{"arm_l", ""}});
    REQUIRE(scene.ready);
    CHECK(scene.Rename(RetargetSide::Source, "", "leg") == ErrorCode::InvalidArgument);
    CHECK(scene.Rename(RetargetSide::Target, "arm_l", "") == ErrorCode::InvalidArgument);
    CHECK((scene.HasMap({{"arm_l", ""}})));
}

// 프로필은 이름을 바꾼 step을 계속 부른다. 사슬이 다른 값도 하나도 잃지 않는다.
TEST(PoseRetargetEdit_RenamesSteps) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    const uint32 first = scene.AddProfile("Near");
    const uint32 second = scene.AddProfile("Far");
    scene.Override(first, "Chains", "arm_l", "rotationAlpha", "0.5");
    scene.Override(first, "Chains", "arm_r", "rotationAlpha", "0.5");
    scene.Override(first, "Floor", "", "isEnabled", "false");
    // 전에 지운 step이 남긴 값이다. 새 이름이 같아도 되살아나지 않는다.
    scene.Override(second, "Body", "", "isEnabled", "false");
    scene.Override(second, "chains", "", "lodLimit", "2");
    REQUIRE(scene.ready);
    CHECK(scene.RenameStep(scene.StepHandle(All::Chains), "Body") == ErrorCode::None);
    CHECK(steps.chains->name == scene.Intern("Body"));
    const Array<RetargetOverride>& changes = scene.Profile(first).overrides;
    REQUIRE(changes.Size() == 3 && scene.Profile(second).overrides.Size() == 1);
    CHECK(changes[0].step == steps.chains->name && changes[0].chain == scene.Intern("arm_l"));
    CHECK(changes[1].step == steps.chains->name && changes[1].chain == scene.Intern("arm_r"));
    CHECK(changes[2].step == steps.floor->name);
    CHECK(scene.Profile(second).overrides[0].step == steps.chains->name);
    CHECK(scene.Profile(second).overrides[0].field.View() == "lodLimit");
    CHECK(scene.Issues().IsEmpty());

    const ObjectHandle floor = steps.ik->goalSteps.View()[All::Floor];
    CHECK(scene.RenameStep(floor, "Ground") == ErrorCode::None);
    CHECK(changes[2].step == scene.Intern("Ground") && steps.floor->name == changes[2].step);

    // 대소문자만 바꿔도 저장하는 글자가 바뀐다.
    CHECK(scene.RenameStep(floor, "GROUND") == ErrorCode::None);
    CHECK(IsSameNameText(steps.floor->name, scene.Intern("GROUND")));
    CHECK(changes.Size() == 3 && IsSameNameText(changes[2].step, steps.floor->name));
}

TEST(PoseRetargetEdit_RenamesOneOfTheStepsOfTheSameName) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    steps.pelvis->name = steps.floor->name = scene.Intern("Same");
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "Same", "", "lodLimit", "1");
    scene.Override(profile, "", "", "lodLimit", "1");
    REQUIRE(scene.ready);
    // 이름이 없던 step에 이름을 붙여도 빈 이름을 적은 값은 그대로다.
    CHECK(scene.RenameStep(scene.StepHandle(All::Root), "Root") == ErrorCode::None);
    CHECK(scene.RenameStep(scene.StepHandle(All::Pelvis), "Pelvis") == ErrorCode::None);
    const Array<RetargetOverride>& changes = scene.Profile(profile).overrides;
    CHECK(changes[0].step == steps.floor->name && changes[1].step == Name{});
    CHECK(steps.pelvis->name == scene.Intern("Pelvis"));
    const ObjectHandle floor = steps.ik->goalSteps.View()[All::Floor];
    CHECK(scene.RenameStep(floor, "Floor") == ErrorCode::None);
    CHECK(changes[0].step == scene.Intern("Floor") && changes[1].step == Name{});
}

// 이름이 없는 step이 하나뿐이어도 빈 이름을 적은 값은 그 step의 것이 아니다.
TEST(PoseRetargetEdit_NamingAStepTakesNoValues) {
    EditScene scene;
    (void)scene.AddStep<ChainRetargetStepDefinition>();
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "", "", "lodLimit", "1");
    REQUIRE(scene.ready);
    CHECK(scene.RenameStep(scene.StepHandle(0), "Chains") == ErrorCode::None);
    CHECK(scene.Changes(profile, {""}));
}

// 전에 지운 step이 남긴 값은 어느 프로필에 있어도, 이름이 없던 step에도 되살아나지 않는다.
TEST(PoseRetargetEdit_RenamedStepsTakeNoStaleValues) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    steps.chains->name = steps.pole->name = scene.Intern("Same");
    const uint32 first = scene.AddProfile("First");
    const uint32 second = scene.AddProfile("Second");
    for (const StringView name : {"A", "Same", "B", "C"}) {
        scene.Override(first, name, "", "lodLimit", "1");
        scene.Override(second, name == "Same" ? StringView("A") : name, "", "lodLimit", "1");
    }

    REQUIRE(scene.ready);
    CHECK(scene.RenameStep(scene.StepHandle(All::Root), "A") == ErrorCode::None);
    CHECK((scene.Changes(first, {"Same", "B", "C"}) && scene.Changes(second, {"B", "C"})));
    CHECK(scene.RenameStep(scene.StepHandle(All::Chains), "B") == ErrorCode::None);
    CHECK((scene.Changes(first, {"Same", "C"}) && scene.Changes(second, {"C"})));
    CHECK(scene.RenameStep(scene.StepHandle(All::Pole), "C") == ErrorCode::None);
    CHECK((scene.Changes(first, {"C"}) && scene.Changes(second, {})));
}

// 지운 step의 값은 목표 step의 것까지 지운다. 이름이 같은 step이 남으면 그 값은 둔다.
TEST(PoseRetargetEdit_RemovesTheOverridesOfAStep) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    steps.root->name = steps.floor->name = scene.Intern("Same");
    const uint32 first = scene.AddProfile("First");
    const uint32 second = scene.AddProfile("Second");
    for (const StringView name : {"IK", "Pin", "Goal", "Same", "Offset", ""}) {
        scene.Override(first, name, "", "lodLimit", "1");
    }

    scene.Override(second, "Offset", "", "lodLimit", "1");
    REQUIRE(scene.ready);
    CHECK(scene.RemoveOverrides({}) == ErrorCode::NotFound);
    CHECK(scene.RemoveOverrides(scene.Asset()) == ErrorCode::NotFound);
    CHECK(scene.RemoveOverrides(steps.ik->goalSteps.View()[All::Offset]) == ErrorCode::None);
    CHECK((scene.Changes(first, {"IK", "Pin", "Goal", "Same", ""}) && scene.Changes(second, {})));
    steps.pole->name = Name{};
    CHECK(scene.RemoveOverrides(scene.StepHandle(All::Pole)) == ErrorCode::None);
    CHECK((scene.Changes(first, {"IK", "Pin", "Goal", "Same", ""})));
    CHECK(scene.RemoveOverrides(scene.StepHandle(All::Ik)) == ErrorCode::None);
    CHECK((scene.Changes(first, {"Pin", "Same", ""})));
    CHECK(scene.RemoveOverrides(scene.StepHandle(All::Root)) == ErrorCode::None);
    CHECK((scene.Changes(first, {"Pin", "Same", ""})));
}

// 저장하느라 읽는 중인 step은 고치지 않는다. 프로필도 그대로다.
TEST(PoseRetargetEdit_RenamesNothingWhileTheStepIsBeingSaved) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "Pole", "", "lodLimit", "1");
    scene.Override(profile, "Free", "", "lodLimit", "1");
    REQUIRE(scene.ready);
    const ObjectHandle pole = scene.StepHandle(All::Pole);
    {
        const auto pin = scene.registry.PinForEncode(scene.access, pole);
        REQUIRE(pin.IsOk());
        CHECK(scene.RenameStep(pole, "Free") == ErrorCode::Busy);
        CHECK(steps.pole->name == scene.Intern("Pole"));
        CHECK((scene.Changes(profile, {"Pole", "Free"})));
    }

    CHECK(scene.RenameStep(pole, "Free") == ErrorCode::None);
    CHECK((scene.Changes(profile, {"Free"})));
}

TEST(PoseRetargetEdit_RefusesWrongStepNames) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "Pelvis", "", "lodLimit", "1");
    REQUIRE(scene.ready);
    const ObjectHandle pelvis = scene.StepHandle(All::Pelvis);
    CHECK(scene.RenameStep(pelvis, "") == ErrorCode::InvalidArgument);
    CHECK(scene.RenameStep(pelvis, "root") == ErrorCode::AlreadyExists);
    CHECK(scene.RenameStep(pelvis, "Weapon") == ErrorCode::AlreadyExists);
    CHECK(scene.RenameStep({}, "Free") == ErrorCode::NotFound);
    CHECK(scene.RenameStep(scene.Asset(), "Free") == ErrorCode::NotFound);
    CHECK(scene.RenameStep(pelvis, "Pelvis") == ErrorCode::None);
    CHECK(steps.pelvis->name == scene.Intern("Pelvis"));
    CHECK(scene.Profile(profile).overrides[0].step == steps.pelvis->name);
    REQUIRE(scene.registry.Discard(scene.access, pelvis));
    CHECK(scene.RenameStep(pelvis, "Free") == ErrorCode::NotFound);
}

TEST(PoseRetargetEdit_MakesUniqueStepNames) {
    EditScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.IsStepName("IK", "IK"));
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    auto* const floor = scene.AddGoalStep<FloorGoalStepDefinition>(0);
    REQUIRE(scene.ready);
    ik->name = scene.Intern("ik");
    CHECK(scene.IsStepName("IK", "IK_1"));
    floor->name = scene.Intern("IK_1");
    CHECK(scene.IsStepName("IK", "IK_2"));
    CHECK(scene.IsStepName("IK_1", "IK_2"));
    floor->name = scene.Intern("IK_7");
    CHECK(scene.IsStepName("IK_7", "IK_8"));
    CHECK(scene.IsStepName("IK_2", "IK_2"));
    CHECK(scene.IsStepName("Floor", "Floor"));
    // 번호의 상한을 넘으면 번호가 아니라 글자다.
    floor->name = scene.Intern("IK_2147483646");
    CHECK(scene.IsStepName("IK_2147483646", "IK_2147483647"));

    // 이름을 바꾸는 step 자신의 이름은 겹친 것이 아니다.
    const ObjectHandle step = scene.StepHandle(0);
    auto own = UniqueRetargetStepName(scene.registry, scene.access, scene.Asset(), "IK", step);
    REQUIRE(own.IsOk());
    CHECK(IsSameNameText(own.Value(), scene.Intern("IK")));
    floor->name = scene.Intern("Floor");
    auto taken = UniqueRetargetStepName(scene.registry, scene.access, scene.Asset(), "Floor", step);
    REQUIRE(taken.IsOk());
    CHECK(taken.Value() == scene.Intern("Floor_1"));

    auto empty = UniqueRetargetStepName(scene.registry, scene.access, scene.Asset(), "");
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
}

TEST(PoseRetargetEdit_AddsTheDefaultSteps) {
    EditScene scene;
    REQUIRE(scene.ready);
    // 두 번째에는 이름만 다르다.
    const struct {
        usize first;
        StringView names[4];
    } rounds[] = {
        {0, {"Pelvis", "Chains", "IK", "Root Motion"}},
        {4, {"Pelvis_1", "Chains_1", "IK_1", "Root Motion_1"}},
    };
    for (const auto& round : rounds) {
        REQUIRE(AddDefaultRetargetSteps(scene.registry, scene.access, scene.Asset()));
        const Span<const ObjectHandle> steps = scene.Retarget().steps.View();
        REQUIRE(steps.Size() == round.first + 4);
        const auto* const pelvis =
            asset_test::Pointer<PelvisRetargetStepDefinition>(scene.registry, steps[round.first]);
        const auto* const chains = asset_test::Pointer<ChainRetargetStepDefinition>(
            scene.registry, steps[round.first + 1]);
        const auto* const ik =
            asset_test::Pointer<IkRetargetStepDefinition>(scene.registry, steps[round.first + 2]);
        const auto* const root =
            asset_test::Pointer<RootMotionStepDefinition>(scene.registry, steps[round.first + 3]);
        REQUIRE(pelvis != nullptr);
        REQUIRE(chains != nullptr);
        REQUIRE(ik != nullptr);
        REQUIRE(root != nullptr);
        CHECK(pelvis->name == scene.Intern(round.names[0]));
        CHECK(chains->name == scene.Intern(round.names[1]));
        CHECK(ik->name == scene.Intern(round.names[2]));
        CHECK(root->name == scene.Intern(round.names[3]));
        CHECK(chains->settings.chains.Size() == 6);
        CHECK(ik->settings.chains.Size() == 4);
    }

    CHECK(scene.Issues().IsEmpty());
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    const auto binding = scene.BindTo(made);
    REQUIRE(binding.Get() != nullptr);
    CHECK(binding->Issues().IsEmpty());
}

TEST(PoseRetargetEdit_NeedsNames) {
    EditScene scene;
    REQUIRE(scene.ready);
    OtherRegistry other(scene, nullptr);
    REQUIRE(other.ready);
    const ObjectHandle asset = other.AddRetarget();
    REQUIRE(other.ready);
    ObjectRegistry& registry = *other.registry;
    const ObjectAccessContext access = registry.OwnerAccess();
    const usize rows = other.Retarget(asset).chainMap.Size();
    auto similar = MapRetargetChains(registry, access, asset, Match::SimilarName, MapRows::All);
    CHECK(!similar && similar.Error() == ErrorCode::NotReady);
    CHECK(other.Retarget(asset).chainMap.Size() == rows);
    CHECK(MapRetargetChains(registry, access, asset, Match::SameName, MapRows::All).IsOk());
    auto name = UniqueRetargetStepName(registry, access, asset, "IK");
    CHECK(!name && name.Error() == ErrorCode::NotReady);
    auto added = AddDefaultRetargetSteps(registry, access, asset);
    CHECK(!added && added.Error() == ErrorCode::NotReady);
    CHECK(other.Retarget(asset).steps.IsEmpty());
}

// 어디에서 할당하지 못해도 짝은 다 바뀌거나 그대로다.
TEST(PoseRetargetEdit_MapsAllRowsOrNone) {
    EditScene scene;
    scene.SetMap({{"spine", "head"}});
    REQUIRE(scene.ready);
    OtherRegistry other(scene, &scene.body.names);
    REQUIRE(other.ready);
    const ObjectHandle asset = other.AddRetarget();
    REQUIRE(other.ready);
    ObjectRegistry& registry = *other.registry;
    uint64 failures = 0;
    for (;; ++failures) {
        REQUIRE(failures < 1000);
        other.allocator.FailOnAttempt(failures + 1);
        auto mapped = MapRetargetChains(registry, registry.OwnerAccess(), asset, Match::SimilarName,
                                        MapRows::All);
        other.allocator.DisableFailure();
        if (mapped) {
            break;
        }

        CHECK(mapped.Error() == ErrorCode::OutOfMemory);
        REQUIRE(other.Retarget(asset).chainMap.Size() == 1);
        CHECK(other.Retarget(asset).chainMap[0].sourceChain == scene.Intern("head"));
    }

    CHECK(failures > 2);
    CHECK(other.Retarget(asset).chainMap.Size() == 6);
}

// 중간에 할당하지 못하면 앞의 step만 남고, 목록에 없는 객체를 남기지 않는다.
TEST(PoseRetargetEdit_LeavesNoStepOutsideTheList) {
    EditScene scene;
    REQUIRE(scene.ready);
    OtherRegistry other(scene, &scene.body.names);
    REQUIRE(other.ready);
    ObjectRegistry& registry = *other.registry;
    const ObjectAccessContext access = registry.OwnerAccess();
    const StringView objects[] = {"PelvisStep", "ChainStep", "IkStep", "RootMotionStep"};
    uint64 failures = 0;
    for (;; ++failures) {
        REQUIRE(failures < 1000);
        const ObjectHandle asset = other.AddRetarget();
        REQUIRE(other.ready);
        other.allocator.FailOnAttempt(failures + 1);
        auto added = AddDefaultRetargetSteps(registry, access, asset);
        other.allocator.DisableFailure();
        const usize count = other.Retarget(asset).steps.Size();
        for (usize index = 0; index < 4; ++index) {
            auto taken = registry.IsNameTaken(access, asset, objects[index]);
            REQUIRE(taken.IsOk());
            CHECK(taken.Value() == (index < count));
        }

        if (added) {
            CHECK(count == 4);
            break;
        }

        CHECK(added.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(failures > 8);
}

TEST(PoseRetargetEdit_FillsRowsThatOwnMemory) {
    RetargetScene scene;
    const Name names[] = {scene.Intern("a"), scene.Intern("b")};
    RetargetChainEdit edit(RetargetChainEdit::Fill{names, {}, {}, nullptr});
    test::NFailAllocator failing(scene.allocator);
    Array<ListRow> rows(failing);
    {
        ListRow row(failing);
        row.chain = names[1];
        REQUIRE(row.values.TryPushBack(7).IsOk());
        REQUIRE(rows.TryPushBack(Move(row)).IsOk());
    }

    // 자리를 잡지 못하면 목록은 그대로다.
    failing.FailFromAttempt(1);
    auto failed = edit.Rows(rows, RetargetChainRows::All);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].values.Size() == 1);

    REQUIRE(edit.Rows(rows, RetargetChainRows::All));
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0].chain == names[1]);
    REQUIRE(rows[0].values.Size() == 1);
    CHECK(rows[0].values[0] == 7);
    CHECK(rows[1].chain == names[0]);
    CHECK(rows[1].values.IsEmpty());

    // 이름 저장소가 없으면 이름을 만들지 못한다.
    CHECK(!edit.IsNewStep());
    auto name = edit.Intern("hand_l");
    CHECK(!name && name.Error() == ErrorCode::NotReady);
}

} // namespace rocks
