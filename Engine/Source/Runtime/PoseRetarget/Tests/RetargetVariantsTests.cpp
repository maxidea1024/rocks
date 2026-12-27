#include "../../IkRig/Tests/IkRigTestSupport.h"
#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RetargetVariants.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 켠 프로필의 조합마다 둔 실행 사본의 시험이다(Docs/Design/PoseRetarget 5.2절).
namespace rocks {

namespace retarget_variants_tests_file {

using namespace retarget_test;
using ik_test::RigWarnings;
using pose_retarget_fixture::TestLiftStepDefinition;
using Made = SharedPtr<const RetargetTemplate>;

// 프로필 i가 step "Lift"의 LOD를 i로 바꾸는 장면이다. 이름은 P0, P1, …이다.
class VariantScene : public RetargetProfileScene {
public:
    static constexpr uint32 ProfileCount = RetargetVariants::MaxKept + 2;

    VariantScene() noexcept : failing(env.allocator), variants(registry, Asset(), failing) {
        lift = AddStep<TestLiftStepDefinition>();
        if (!ready) {
            return;
        }

        lift->name = Intern("Lift");
        lift->bone = Intern("head");
        for (uint32 index = 0; index < ProfileCount; ++index) {
            StringBuilder<8> name(env.allocator);
            StringBuilder<8> value(env.allocator);
            name.AppendFormat("P{}", index);
            value.AppendFormat("{}", index);
            Override(AddProfile(name.View()), "Lift", "", "lodLimit", value.View());
        }
    }

    Name Number(uint32 profile) noexcept {
        return Profile(profile).name;
    }

    // 실패하면 비어 있다.
    Made Find(std::initializer_list<Name> names) noexcept {
        auto made = variants.Find(access, Span<const Name>(names.begin(), names.size()));
        return made ? Move(made.Value()) : Made();
    }

    Made FindDefault() noexcept {
        auto made = variants.Find(access);
        return made ? Move(made.Value()) : Made();
    }

    TestLiftStepDefinition* lift = nullptr;
    test::NFailAllocator failing;
    RetargetVariants variants;
};

int32 LodOf(const Made& made) noexcept {
    return made.Get() != nullptr && made->steps.Size() == 1 ? made->steps[0].lodLimit : -2;
}

// 켜지는 프로필과 차례가 같으면 같은 사본이다.
TEST(RetargetVariants_KeepsOneTemplatePerCombination) {
    VariantScene scene;
    REQUIRE(scene.ready);
    scene.Profile(2).parent = scene.Number(1);
    const Name one = scene.Number(1);
    const Name two = scene.Number(2);
    const Name three = scene.Number(3);
    const Made child = scene.Find({two});
    CHECK(LodOf(child) == 2);
    CHECK(scene.variants.KeptCount() == 1);
    CHECK(scene.Find({one, two}).Get() == child.Get());
    CHECK(scene.Find({two, one, two}).Get() == child.Get());
    CHECK(scene.Find({two, scene.Intern("Gone")}).Get() == child.Get());
    CHECK(scene.variants.KeptCount() == 1);

    // 차례가 다르거나, 앞부분만 같거나, 하나도 켜지 않은 것은 다른 조합이다.
    const Made parent = scene.Find({one});
    const Made more = scene.Find({two, three});
    const Made turned = scene.Find({three, two});
    const Made none = scene.Find({});
    CHECK(LodOf(parent) == 1 && LodOf(more) == 3 && LodOf(turned) == 2);
    CHECK(LodOf(none) == EveryRetargetLod);
    CHECK(turned.Get() != child.Get());
    CHECK(scene.variants.KeptCount() == 5);
    CHECK(scene.Find({one}).Get() == parent.Get());

    // 기본으로 켜는 것도 풀어서 견준다.
    CHECK(scene.FindDefault().Get() == none.Get());
    scene.Profile(2).isActiveByDefault = true;
    CHECK(scene.FindDefault().Get() == child.Get());
    CHECK(scene.variants.KeptCount() == 5);
    CHECK(scene.ready);
}

// 돌아오는 parent는 켠 이름에 따라 차례가 다르다. 사본에도 그 차례대로 쓴다.
TEST(RetargetVariants_KeepsTheOrderOfLoopedParents) {
    VariantScene scene;
    REQUIRE(scene.ready);
    scene.Profile(1).parent = scene.Number(2);
    scene.Profile(2).parent = scene.Number(1);
    CHECK(LodOf(scene.Find({scene.Number(1)})) == 1);
    CHECK(LodOf(scene.Find({scene.Number(2)})) == 2);
    CHECK(scene.variants.KeptCount() == 2);
}

// 상한을 넘으면 가장 오래 찾지 않은 것을 놓는다. 준 사본은 남는다.
TEST(RetargetVariants_DropsTheOldestCombination) {
    VariantScene scene;
    REQUIRE(scene.ready);
    scene.lift->name = Name{};
    REQUIRE(scene.FindDefault().Get() != nullptr);
    scene.variants.Reset();
    scene.lift->name = scene.Intern("Lift");
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    constexpr uint32 Limit = static_cast<uint32>(RetargetVariants::MaxKept);
    Made made[Limit];
    for (uint32 index = 0; index < Limit; ++index) {
        made[index] = scene.Find({scene.Number(index)});
        REQUIRE(LodOf(made[index]) == static_cast<int32>(index));
    }

    // 0번을 다시 찾았으므로 1번이 가장 오래되었다.
    CHECK(scene.Find({scene.Number(0)}).Get() == made[0].Get());
    CHECK(warnings.Count() == 0);
    CHECK(LodOf(scene.Find({scene.Number(Limit)})) == static_cast<int32>(Limit));
    CHECK(scene.variants.KeptCount() == Limit);
    CHECK(warnings.CountWith("more than 16 combinations of profiles") == 1);
    CHECK(scene.Find({scene.Number(0)}).Get() == made[0].Get());
    for (uint32 index = 2; index < Limit; ++index) {
        CHECK(scene.Find({scene.Number(index)}).Get() == made[index].Get());
    }

    // 놓은 것은 다시 만든다. 이번에는 다른 것을 놓고, 다시 알리지 않는다.
    CHECK(LodOf(made[1]) == 1);
    const Made again = scene.Find({scene.Number(1)});
    CHECK(LodOf(again) == 1 && again.Get() != made[1].Get());
    CHECK(scene.Find({scene.Number(0)}).Get() == made[0].Get());
    CHECK(scene.variants.KeptCount() == Limit);
    CHECK(warnings.Count() == 1);
    CHECK(scene.ready);
}

// 에셋의 잘못, 없는 프로필, rig의 잘못은 조합이 여럿이어도 한 번만 알린다.
TEST(RetargetVariants_WarnsOnce) {
    VariantScene scene;
    scene.AddStepHandle(ObjectHandle{});
    REQUIRE(scene.ready);
    IkRig& rig = scene.Rig(RetargetSide::Target);
    REQUIRE(rig.goals.TryPushBack({}));
    const Name gone = scene.Intern("Gone");
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    const auto count = [&]() noexcept {
        CHECK(scene.FindDefault().Get() != nullptr);
        CHECK(scene.Find({scene.Number(1), gone, gone}).Get() != nullptr);
        CHECK(scene.Find({gone, scene.Number(2)}).Get() != nullptr);
    };
    count();
    CHECK(warnings.CountWith("the step entry is empty") == 1);
    CHECK(warnings.CountWith("there is no profile \"Gone\"") == 1);
    const uint32 rigWarnings = warnings.CountWith("IK Rig (");
    const uint32 once = warnings.Count();
    CHECK(rigWarnings > 0 && once == rigWarnings + 2);
    CHECK(scene.Find({scene.Intern("Lost")}).Get() != nullptr);
    CHECK(warnings.CountWith("there is no profile \"Lost\"") == 1);
    CHECK(warnings.Count() == once + 1);

    // Reset하면 모두 다시 만들고 다시 알린다.
    const Made before = scene.FindDefault();
    scene.variants.Reset();
    CHECK(scene.variants.KeptCount() == 0);
    count();
    CHECK(scene.FindDefault().Get() != before.Get());
    CHECK(warnings.Count() == 2 * once + 1);
    CHECK(scene.ready);
}

// 조합들은 같은 rig의 사본을 쓴다. 고친 에셋은 Reset한 뒤에 보인다.
TEST(RetargetVariants_SharesTheRigs) {
    RetargetProfileScene scene;
    const AllRetargetSteps steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    scene.Override(scene.AddProfile("Less"), "IK", "arm_r", "positionAlpha", "0.5");
    REQUIRE(scene.ready);
    RetargetVariants variants(scene.registry, scene.Asset(), scene.env.allocator);
    const auto rigOf = [&](std::initializer_list<Name> names) noexcept {
        auto made = variants.Find(scene.access, Span<const Name>(names.begin(), names.size()));
        const auto binding = made ? scene.BindTo(made.Value()) : SharedPtr<const RetargetBinding>();
        return binding.Get() != nullptr && binding->IkRigs().Size() == 1
                   ? SharedPtr<const IkRigBinding>(binding->IkRigs()[0])
                   : SharedPtr<const IkRigBinding>();
    };
    const auto usual = rigOf({});
    const auto less = rigOf({scene.Intern("Less")});
    REQUIRE(usual.Get() != nullptr && less.Get() != nullptr);
    CHECK(&usual->Template() == &less->Template());

    const usize goals = usual->Template().Goals().Size();
    IkRigGoal goal;
    goal.name = scene.Intern("new");
    goal.bone = scene.Intern("head");
    REQUIRE(scene.Rig(RetargetSide::Target).goals.TryPushBack(goal));
    CHECK(rigOf({})->Template().Goals().Size() == goals);
    variants.Reset();
    CHECK(rigOf({})->Template().Goals().Size() == goals + 1);
    CHECK(scene.ready);
}

TEST(RetargetVariants_ReportsMissingMemory) {
    VariantScene scene;
    scene.AddStepHandle(ObjectHandle{});
    REQUIRE(scene.ready);
    const Name profiles[] = {scene.Number(1), scene.Intern("Gone")};
    const auto find = [&]() noexcept {
        auto made = scene.variants.Find(scene.access, profiles);
        return made ? ErrorCode::None : made.Error();
    };
    REQUIRE(scene.FindDefault().Get() != nullptr);
    scene.variants.Reset();
    scene.failing.DisableFailure();
    CHECK(find() == ErrorCode::None);
    const uint64 attempts = scene.failing.Attempts();
    CHECK(attempts > 20);
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        scene.variants.Reset();
        RigWarnings warnings;
        REQUIRE(warnings.ready);
        scene.failing.FailOnAttempt(attempt);
        const ErrorCode found = find();
        scene.failing.DisableFailure();
        failures += found == ErrorCode::OutOfMemory ? 1 : 0;
        CHECK(found == ErrorCode::OutOfMemory || found == ErrorCode::None);
        CHECK(scene.variants.KeptCount() == (found == ErrorCode::None ? 1 : 0));
        // 실패한 뒤에도 다시 찾을 수 있다.
        CHECK(find() == ErrorCode::None);
        // 알리기 전에 실패했으면 다시 찾을 때 알리고, 이미 알렸으면 되풀이하지 않는다.
        CHECK(warnings.CountWith("the step entry is empty") == 1);
        CHECK(warnings.CountWith("there is no profile \"Gone\"") == 1);
        CHECK(LodOf(scene.Find({scene.Number(1)})) == 1);
    }

    // 다시 쓰는 용량이 있는 몇 자리만 빼고 모두 실패한다.
    CHECK(failures + 4 >= attempts);
}

// 읽지 못하는 에셋은 갖고 있는 조합이 있어도 실패한다.
TEST(RetargetVariants_FailsWithoutTheAsset) {
    VariantScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.FindDefault().Get() != nullptr);
    scene.SetRig(RetargetSide::Source, ObjectHandle{});
    CHECK(scene.FindDefault().Get() != nullptr);
    auto made = scene.variants.Find(scene.access, Span<const Name>(&scene.Profile(1).name, 1));
    CHECK(!made && made.Error() == ErrorCode::NotFound);
    CHECK(scene.variants.KeptCount() == 1);
    RetargetVariants other(scene.registry, scene.assets[RetargetAssetScene::SourcePackage],
                           scene.env.allocator);
    auto wrong = other.Find(scene.access);
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
    CHECK(other.KeptCount() == 0);
}

} // namespace retarget_variants_tests_file

} // namespace rocks
