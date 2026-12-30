#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/FilterBoneStep.h"
#include "../Private/OneEuroRotationFilter.h"
#include "RetargetBoneScene.h"
#include "RetargetUeBones.h"

#include <Base/InitializerList.h>
#include <IkRig/IkMath.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 본의 회전을 부드럽게 하는 step이다(Docs/Design/PoseRetarget 4.3절).
namespace rocks::retarget_filter_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr double Frame = 1.0 / 60.0;
// 자손을 먼저 적고 한 본을 두 번 적는다. 걸러지는 차례는 부모부터다.
constexpr StringView Filtered[] = {"hand_l", "spine_1", "lowerarm_l", "spine_1"};

struct FilterScene : BoneScene {
    explicit FilterScene(uint64 seed) noexcept : BoneScene(seed), settings(allocator) {
    }

    void AddBone(StringView bone) noexcept {
        ready = ready && settings.bones.TryPushBack(Intern(bone)).IsOk();
    }

    bool BindFilter() noexcept {
        AddBoneStep(FilterBoneStep::Make(settings, allocator));
        return BindBones();
    }

    // 부모부터 차례로, 부모를 따라간 본의 회전을 UE의 필터로 거른 것이다.
    Array<Transform3d> Expected(double deltaSeconds) noexcept {
        Array<Transform3d> made(allocator);
        for (uint32 bone = 0; bone < target.Count(); ++bone) {
            Transform3d own = before[bone];
            if (target.parents[bone] >= 0) {
                const usize parent = static_cast<usize>(target.parents[bone]);
                own = Transform3d::MultiplyDiscardShear(own.RelativeToDiscardShear(before[parent]),
                                                        made[parent]);
            }

            for (usize index = 0; index < 3; ++index) {
                if (bone != target.Find(Filtered[index])) {
                    continue;
                }

                const Quatd filtered = filters[index].Update(
                    own.rotation, deltaSeconds, static_cast<double>(settings.cutoffFrequency),
                    static_cast<double>(settings.responsiveness),
                    static_cast<double>(settings.velocityCutoffFrequency));
                own.rotation = ik_math::BlendRotation(own.rotation, filtered,
                                                      static_cast<double>(settings.alpha));
            }

            ready = ready && made.TryPushBack(own).IsOk();
        }

        return made;
    }

    FilterBoneSettings settings;
    UeOneEuroRotation filters[3];
};

} // namespace

TEST(RetargetRotationFilter_MatchesUe) {
    RandomStream random(1100);
    for (uint32 round = 0; round < 40; ++round) {
        const OneEuroSettings settings{.cutoffFrequency = 10.0 * random.NextDouble01(),
                                       .responsiveness = 2.0 * random.NextDouble01(),
                                       .velocityCutoffFrequency = 60.0 * random.NextDouble01()};
        OneEuroRotationFilter filter;
        UeOneEuroRotation ue;
        Quatd rotation = ik_test::RandomRotation(random);
        for (uint32 frame = 0; frame < 200; ++frame) {
            // 한 번에 크게 도는 프레임과, 부호가 다른 같은 회전도 있다.
            const double turn = random.NextDouble01() < 0.05 ? 3.0 : 0.1;
            const Vec3d axis = ik_test::RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitZ());
            rotation = ik_math::Renormalize(Quatd::FromUnitAxisAngle(axis, turn) * rotation);
            if (random.NextDouble01() < 0.2) {
                rotation = Quatd(-rotation.x, -rotation.y, -rotation.z, -rotation.w);
            }

            const double delta =
                random.NextDouble01() < 0.1 ? 0.5 : 0.001 + 0.03 * random.NextDouble01();
            const Quatd expected =
                ue.Update(rotation, delta, settings.cutoffFrequency, settings.responsiveness,
                          settings.velocityCutoffFrequency);
            CHECK(
                ik_test::NearRotation(expected, filter.Update(rotation, delta, settings), 1.0e-5));
        }
    }
}

// 멈춘 회전은 그대로이고, 시간이 가지 않으면 앞의 결과를 준다.
TEST(RetargetRotationFilter_HoldsAndForgets) {
    const OneEuroSettings settings;
    OneEuroRotationFilter filter;
    const Quatd first = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 1.0);
    const Quatd second = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 1.5);
    CHECK(filter.Update(second, 0.0, settings) == second);
    CHECK(filter.Update(first, Frame, settings) == first);
    for (uint32 frame = 0; frame < 10; ++frame) {
        CHECK(ik_test::NearRotation(first, filter.Update(first, Frame, settings), 1.0e-6));
    }

    const Quatd late = filter.Update(second, Frame, settings);
    CHECK(AngularDistance(first, late) > 0.01);
    CHECK(AngularDistance(second, late) > 0.01);
    CHECK(filter.Update(first, 0.0, settings) == late);
    filter.Forget();
    CHECK(filter.Update(second, Frame, settings) == second);
}

TEST(RetargetFilter_FiltersFromTheParentDown) {
    for (const float alpha : {1.0f, 0.4f}) {
        FilterScene scene(1101);
        for (const StringView bone : Filtered) {
            scene.AddBone(bone);
        }

        scene.settings.alpha = alpha;
        REQUIRE(scene.BindFilter());
        CHECK(scene.binding->Issues().IsEmpty());
        bool isMoved = false;
        for (uint32 frame = 0; frame < 40; ++frame) {
            scene.PoseSource();
            const double delta = Frame * (0.5 + scene.random.NextDouble01());
            CHECK(scene.RunBones({}, delta).rejectedStep == RetargetResult::None);
            CHECK(NearPose(scene.Expected(delta).View(), scene.result.View(), 5.0e-3, 5.0e-4));
            isMoved = isMoved || !scene.IsStill("finger_l");
        }

        CHECK(isMoved);
    }
}

// LOD로 빠졌던 본과 다시 시작한 runner는 앞의 회전을 잊는다.
TEST(RetargetFilter_ForgetsWhenTheBoneLeaves) {
    FilterScene scene(1102);
    scene.AddBone("hand_l");
    scene.AddBone("hand_r");
    REQUIRE(scene.BindFilter());
    scene.PoseSource();
    (void)scene.RunBones();
    CHECK(scene.IsStill("hand_l"));
    scene.PoseSource();
    (void)scene.RunBones();
    CHECK(!scene.IsStill("hand_l"));
    const StringView hand = "hand_l";
    CHECK(scene.RunBones({&hand, 1}).rejectedStep == RetargetResult::None);
    scene.PoseSource();
    (void)scene.RunBones();
    CHECK(scene.IsStill("hand_l"));
    CHECK(!scene.IsStill("hand_r"));
    scene.runner.Forget();
    scene.PoseSource();
    (void)scene.RunBones();
    CHECK(scene.IsStill("hand_r"));

    // 멈춘 프레임은 앞의 결과에 머문다.
    const Quatd held = scene.After("hand_r").rotation;
    scene.PoseSource();
    (void)scene.RunBones({}, 0.0);
    CHECK(ik_test::NearRotation(held, scene.After("hand_r").rotation, 1.0e-4));
}

TEST(RetargetFilter_ReportsWhatItCannotUse) {
    FilterScene scene(1103);
    scene.AddBone("tail");
    scene.AddBone("hand_l");
    REQUIRE(scene.BindFilter());
    CHECK(scene.CountIssues(Issue::MissingBone, "tail") == 1);
    CHECK(scene.binding->Issues().Size() == 1);
    CHECK(!scene.binding->Issues()[0].isResting);

    for (uint32 field = 0; field < 4; ++field) {
        FilterScene invalid(1104);
        invalid.AddBone("hand_l");
        FilterBoneSettings& settings = invalid.settings;
        float* const fields[] = {&settings.alpha, &settings.cutoffFrequency,
                                 &settings.responsiveness, &settings.velocityCutoffFrequency};
        *fields[field] = NotANumber;
        REQUIRE(invalid.BindFilter());
        CHECK(invalid.CountIssues(Issue::InvalidSetting, "") == 1);
        CHECK(invalid.binding->Steps().Size() == 3);
    }

    // 걸러도 섞지 않거나 본이 없으면 조용히 쉰다.
    for (const bool hasBone : {false, true}) {
        FilterScene off(1105);
        off.settings.alpha = hasBone ? -1.0f : 1.0f;
        if (hasBone) {
            off.AddBone("hand_l");
        }

        REQUIRE(off.BindFilter());
        CHECK(off.binding->Issues().IsEmpty());
        CHECK(off.binding->Steps().Size() == 3);
    }
}

TEST(RetargetFilter_FailsWithoutMemory) {
    FilterScene scene(1106);
    scene.AddBone("hand_l");
    const auto make = [&](Allocator& allocator) noexcept {
        return FilterBoneStep::Make(scene.settings, allocator).Error();
    };
    test::NFailAllocator counted(scene.allocator);
    CHECK(make(counted) == ErrorCode::None);
    CHECK(counted.Attempts() == 2);
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        failing.FailOnAttempt(attempt);
        CHECK(make(failing) == ErrorCode::OutOfMemory);
    }
}

} // namespace rocks::retarget_filter_tests_file
