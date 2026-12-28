#include "RetargetIkScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetBindingSet.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 메시 짝 하나의 연결들의 시험이다(Docs/Design/PoseRetarget 5.2절).
namespace rocks {

namespace retarget_binding_set_tests_file {

using namespace retarget_test;
using Bound = SharedPtr<const RetargetBinding>;

// 같은 IK rig를 쓰는 사본을 여럿 만드는 장면이다.
class SetScene : public IkScene {
public:
    SetScene() noexcept : IkScene(920), failing(allocator), bindings(failing) {
        AddLimbGoals();
        ready = ready && BindWithIk();
    }

    SharedPtr<const RetargetTemplate> Copy() noexcept {
        auto made = SharedPtr<RetargetTemplate>::TryMake(allocator, allocator);
        ready = ready && made.IsOk();
        if (!ready) {
            return {};
        }

        RetargetTemplate& copy = *made.Value();
        copy.source.pelvisBone = retarget->source.pelvisBone;
        copy.target.pelvisBone = retarget->target.pelvisBone;
        ready = copy.source.chains.TryAppend(retarget->source.chains.View()).IsOk() &&
                copy.target.chains.TryAppend(retarget->target.chains.View()).IsOk() &&
                copy.chainMap.TryAppend(retarget->chainMap.View()).IsOk();
        for (const RetargetTemplate::Step& step : retarget->steps) {
            auto cloned = step.step->CloneUnbound(allocator);
            ready = ready && cloned.IsOk() &&
                    copy.steps
                        .TryPushBack(
                            RetargetTemplate::Step{step.index, step.lodLimit, Move(cloned.Value())})
                        .IsOk();
        }

        return SharedPtr<const RetargetTemplate>(Move(made.Value()));
    }

    RetargetBindInput Meshes() const noexcept {
        return {source.Input(), target.Input()};
    }

    Result<Bound> Find(const SharedPtr<const RetargetTemplate>& made) noexcept {
        return bindings.Find(made, Meshes());
    }

    test::NFailAllocator failing;
    RetargetBindingSet bindings;
};

TEST(RetargetBindingSet_BindsEachTemplateOnce) {
    SetScene scene;
    const auto first = scene.Copy();
    const auto second = scene.Copy();
    REQUIRE(scene.ready);
    auto one = scene.Find(first);
    auto two = scene.Find(second);
    REQUIRE(one && two);
    CHECK(one.Value().Get() != two.Value().Get());
    CHECK(&one.Value()->Template() == first.Get() && &two.Value()->Template() == second.Get());
    CHECK(scene.bindings.KeptCount() == 2);
    for (uint32 time = 0; time < 2; ++time) {
        auto again = scene.Find(first);
        REQUIRE(again);
        CHECK(again.Value().Get() == one.Value().Get());
        again = scene.Find(second);
        REQUIRE(again);
        CHECK(again.Value().Get() == two.Value().Get());
    }

    // 같은 rig는 함께 쓴다. 밖에서 준 siblings는 보지 않는다.
    REQUIRE(one.Value()->IkRigs().Size() == 1 && two.Value()->IkRigs().Size() == 1);
    CHECK(one.Value()->IkRigs()[0].Get() == two.Value()->IkRigs()[0].Get());
    CHECK(one.Value()->IkRigs()[0].Get() != scene.binding->IkRigs()[0].Get());
    RetargetBindInput input = scene.Meshes();
    input.siblings = {&scene.binding, 1};
    const auto third = scene.Copy();
    auto three = scene.bindings.Find(third, input);
    REQUIRE(three && three.Value()->IkRigs().Size() == 1);
    CHECK(three.Value()->IkRigs()[0].Get() == one.Value()->IkRigs()[0].Get());
}

// 한 짝에만 쓴다. 비운 뒤에는 다른 짝을 준다.
TEST(RetargetBindingSet_RejectsAnotherMesh) {
    SetScene scene;
    const auto made = scene.Copy();
    REQUIRE(scene.ready);
    // 처음부터 잘못된 뼈대면 아무것도 남지 않는다.
    RetargetBindInput wrong = scene.Meshes();
    wrong.source.names = wrong.source.names.Left(2);
    auto rejected = scene.bindings.Find(made, wrong);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    wrong = scene.Meshes();
    wrong.target.names = wrong.target.names.Left(2);
    rejected = scene.bindings.Find(made, wrong);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.bindings.KeptCount() == 0);

    auto first = scene.Find(made);
    REQUIRE(first);
    for (TestSkeleton* const side : {&scene.source, &scene.target}) {
        const Transform3f kept = side->reference[4];
        side->reference[4].translation.y += 1.0f;
        rejected = scene.Find(made);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        CHECK(scene.bindings.KeptCount() == 1);
        side->reference[4] = kept;
        auto again = scene.Find(made);
        REQUIRE(again);
        CHECK(again.Value().Get() == first.Value().Get());
    }

    scene.target.reference[4].translation.y += 1.0f;
    scene.bindings.Reset();
    CHECK(scene.bindings.KeptCount() == 0);
    auto other = scene.Find(made);
    REQUIRE(other);
    CHECK(other.Value().Get() != first.Value().Get());
    CHECK(other.Value()->IkRigs()[0]->Hierarchy().Matches(scene.target.Input()));
}

TEST(RetargetBindingSet_DropsTheOldest) {
    SetScene scene;
    constexpr usize Limit = RetargetBindingSet::MaxKept;
    SharedPtr<const RetargetTemplate> made[Limit + 1];
    Bound bound[Limit + 1];
    for (usize index = 0; index <= Limit; ++index) {
        made[index] = scene.Copy();
        REQUIRE(scene.ready);
        if (index == Limit) {
            // 0번을 다시 찾아 1번이 가장 오래되게 한다.
            REQUIRE(scene.Find(made[0]));
        }

        auto found = scene.Find(made[index]);
        REQUIRE(found);
        bound[index] = Move(found.Value());
    }

    CHECK(scene.bindings.KeptCount() == Limit);
    for (usize index = 0; index <= Limit; ++index) {
        if (index != 1) {
            auto found = scene.Find(made[index]);
            REQUIRE(found);
            CHECK(found.Value().Get() == bound[index].Get());
        }
    }

    auto again = scene.Find(made[1]);
    REQUIRE(again);
    CHECK(again.Value().Get() != bound[1].Get());
    CHECK(scene.bindings.KeptCount() == Limit);
    CHECK(again.Value()->IkRigs()[0].Get() == bound[1]->IkRigs()[0].Get());
}

TEST(RetargetBindingSet_ReportsMissingMemory) {
    SetScene scene;
    const auto first = scene.Copy();
    const auto second = scene.Copy();
    REQUIRE(scene.ready);
    for (const bool hasFirst : {false, true}) {
        scene.bindings.Reset();
        scene.failing.DisableFailure();
        if (hasFirst) {
            REQUIRE(scene.Find(first));
        }

        for (uint64 attempt = 1;; ++attempt) {
            scene.failing.FailOnAttempt(attempt);
            auto found = scene.Find(second);
            scene.failing.DisableFailure();
            if (found) {
                CHECK(attempt > 20);
                break;
            }

            CHECK(found.Error() == ErrorCode::OutOfMemory);
            CHECK(scene.bindings.KeptCount() == (hasFirst ? 1 : 0));
        }
    }
}

} // namespace retarget_binding_set_tests_file

} // namespace rocks
