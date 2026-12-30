#include "../../IkRig/Tests/IkTestRig.h"
#include "RetargetTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// 뼈대와 pose를 무작위로 만들어 늘 맞아야 하는 성질을 확인한다(Docs/Design/PoseRetarget 5.6절).
namespace rocks::retarget_property_tests_file {

namespace {

using namespace rocks::retarget_test;

constexpr RetargetRotationMode AllRotationModes[] = {
    RetargetRotationMode::Interpolated,
    RetargetRotationMode::OneToOne,
    RetargetRotationMode::OneToOneReversed,
    RetargetRotationMode::MatchChain,
    RetargetRotationMode::MatchScaledChain,
    RetargetRotationMode::CopyLocal,
    RetargetRotationMode::None,
};

constexpr RetargetTranslationMode AllTranslationModes[] = {
    RetargetTranslationMode::None,
    RetargetTranslationMode::GloballyScaled,
    RetargetTranslationMode::Absolute,
    RetargetTranslationMode::StretchUniformly,
    RetargetTranslationMode::StretchNonUniformly,
    RetargetTranslationMode::OrientAndScale,
};

constexpr double PoseAngle = 0.6;
constexpr double PoseDistance = 20.0;

RetargetChainSettings SettingsOf(RetargetRotationMode rotation,
                                 RetargetTranslationMode translation) noexcept {
    RetargetChainSettings settings;
    settings.rotationMode = rotation;
    settings.translationMode = translation;
    return settings;
}

// 골반과 모든 사슬을 옮기는 장면이다.
struct BodyScene : RetargetScene {
    BodyScene(const BodyShape& sourceShape, const BodyShape& targetShape,
              const RetargetChainSettings& settings) noexcept {
        FillBody(source, sourceShape);
        FillBody(target, targetShape);
        AddBodyChains(*this, sourceShape, targetShape);
        AddPelvis();
        AddChainsWith(settings);
        ready = Bind() && binding->Issues().IsEmpty();
    }
};

} // namespace

// 같은 뼈대끼리는 결과가 원본과 같다. 길이가 0인 비틀림 본이 있어도 그렇다.
TEST(RetargetProperty_SameSkeletonKeepsThePose) {
    RandomStream random(71);
    for (const RetargetRotationMode rotation : AllRotationModes) {
        for (const RetargetTranslationMode translation : AllTranslationModes) {
            if (rotation == RetargetRotationMode::None) {
                continue;
            }

            const BodyShape shape{.spineBones = 5, .hasTwist = true, .axes = &random};
            RandomStream same = random;
            BodyScene scene(shape, {.spineBones = 5, .hasTwist = true, .axes = &same},
                            SettingsOf(rotation, translation));
            REQUIRE(scene.ready);
            for (uint32 round = 0; round < 4; ++round) {
                scene.source.ResetPose();
                PoseBody(scene.source, random, PoseAngle, PoseDistance);
                // 사슬에 없는 본은 옮기지 않으므로 원본에서도 돌리지 않는다.
                for (const StringView still : {"neck_0", "finger_l", "finger_r"}) {
                    const uint32 bone = scene.source.Find(still);
                    scene.source.pose[bone] = scene.source.reference[bone];
                }

                const RetargetResult answer = scene.Run();
                CHECK(answer.rejectedStep == RetargetResult::None);
                const Array<Transform3d> expected =
                    scene.source.ComponentOf(scene.source.pose.View());
                CHECK(NearPose(expected.View(), scene.result.View(), 1.0e-3, 1.0e-4));
            }
        }
    }
}

// 원본이 리타깃 pose면 대상도 리타깃 pose다. 원본의 자리를 그대로 쓰는 두 방식은 다르다.
TEST(RetargetProperty_ReferenceGivesReference) {
    RandomStream random(72);
    for (const RetargetRotationMode rotation : AllRotationModes) {
        for (const RetargetTranslationMode translation : AllTranslationModes) {
            const bool matches = rotation == RetargetRotationMode::MatchChain ||
                                 rotation == RetargetRotationMode::MatchScaledChain;
            if (translation == RetargetTranslationMode::Absolute ||
                translation == RetargetTranslationMode::GloballyScaled || matches) {
                continue;
            }

            BodyScene scene({.spineBones = 5, .axes = &random},
                            {.size = 0.6f, .spineBones = 3, .axes = &random, .lengths = &random},
                            SettingsOf(rotation, translation));
            REQUIRE(scene.ready);
            CHECK(scene.Run().rejectedStep == RetargetResult::None);
            const Array<Transform3d> expected =
                scene.target.ComponentOf(scene.target.reference.View());
            CHECK(NearPose(expected.View(), scene.result.View(), 1.0e-3, 1.0e-4));
        }
    }
}

// 크기만 다른 같은 모양의 대상은 자리가 그 배다. 원본의 자리를 그대로 쓰는 Absolute와, 원본의 선에
// 크기를 맞추지 않는 MatchChain은 다르다.
TEST(RetargetProperty_ScaledBodyScalesThePositions) {
    RandomStream random(73);
    for (const RetargetRotationMode rotation : AllRotationModes) {
        for (const RetargetTranslationMode translation : AllTranslationModes) {
            if (rotation == RetargetRotationMode::None ||
                rotation == RetargetRotationMode::MatchChain ||
                translation == RetargetTranslationMode::Absolute) {
                continue;
            }

            for (const float size : {0.5f, 2.0f}) {
                RandomStream same = random;
                BodyScene scene({.axes = &random}, {.size = size, .axes = &same},
                                SettingsOf(rotation, translation));
                REQUIRE(scene.ready);
                PoseBody(scene.source, random, PoseAngle, PoseDistance);
                for (const StringView still : {"neck_0", "finger_l", "finger_r"}) {
                    const uint32 bone = scene.source.Find(still);
                    scene.source.pose[bone] = scene.source.reference[bone];
                }

                (void)scene.Run();
                const Array<Transform3d> expected =
                    scene.source.ComponentOf(scene.source.pose.View());
                CHECK(NearPose(expected.View(), scene.result.View(), 1.0e-3, 1.0e-4,
                               static_cast<double>(size)));
            }
        }
    }
}

// 원본을 통째로 돌리고 옮기면 결과도 함께 돌고, 옮긴 거리는 키 비율만큼이다.
TEST(RetargetProperty_FollowsTheWholeBody) {
    RandomStream random(74);
    for (const RetargetRotationMode rotation : AllRotationModes) {
        for (const RetargetTranslationMode translation : AllTranslationModes) {
            BodyScene scene({.spineBones = 5, .axes = &random},
                            {.size = 0.8f, .spineBones = 3, .axes = &random},
                            SettingsOf(rotation, translation));
            REQUIRE(scene.ready);
            PoseBody(scene.source, random, PoseAngle, PoseDistance);
            Array<Transform3f> component = scene.source.PoseComponent();
            RetargetInput input;
            input.source = component.View();
            (void)scene.Run(input);
            const Array<Transform3d> before = scene.target.ComponentOf(scene.local.View());

            // 골반은 높이의 축(Z) 둘레로 돈 것과 수평으로 옮긴 것만 그대로 따른다.
            const Transform3d whole(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 1.3),
                                    Vec3d(40, -30, 0), Vec3d::One());
            for (Transform3f& bone : component) {
                bone = Transform3d::MultiplyDiscardShear(bone.ToTransform3d(), whole)
                           .RoundToTransform3f();
            }

            (void)scene.Run(input);
            const double ratio = translation == RetargetTranslationMode::Absolute ? 1.0 : 0.8;
            for (uint32 bone = 1; bone < scene.target.Count(); ++bone) {
                // Absolute로 놓은 사슬은 비율 없이, 골반과 나머지는 비율만큼 옮긴다.
                const Vec3d turned = whole.rotation.RotateVector(before[bone].translation);
                const Vec3d moved = scene.result[bone].translation - turned;
                const bool isPelvis = bone == scene.target.Find("pelvis");
                CHECK(ik_test::NearPoint(moved, whole.translation * (isPelvis ? 0.8 : ratio),
                                         1.0e-3));
                CHECK(ik_test::NearRotation(scene.result[bone].rotation,
                                            whole.rotation * before[bone].rotation, 1.0e-4));
            }
        }
    }
}

// 위치 방식이 None이면 어떤 설정에서도 뼈의 길이가 그대로다.
TEST(RetargetProperty_KeepsTheBoneLengths) {
    RandomStream random(75);
    for (const RetargetRotationMode rotation : AllRotationModes) {
        for (const float alpha : {0.0f, 0.4f, 1.0f}) {
            RetargetChainSettings settings = SettingsOf(rotation, RetargetTranslationMode::None);
            settings.rotationAlpha = alpha;
            BodyScene scene({.spineBones = 2, .axes = &random},
                            {.size = 1.4f, .spineBones = 6, .hasTwist = true, .axes = &random},
                            settings);
            REQUIRE(scene.ready);
            PoseBody(scene.source, random, 1.5, PoseDistance);
            (void)scene.Run();
            const Array<Transform3d> reference =
                scene.target.ComponentOf(scene.target.reference.View());
            for (uint32 bone = 2; bone < scene.target.Count(); ++bone) {
                const usize parent = static_cast<usize>(scene.target.parents[bone]);
                const double length =
                    Distance(reference[bone].translation, reference[parent].translation);
                CHECK(math::Abs(Distance(scene.result[bone].translation,
                                         scene.result[parent].translation) -
                                length) < 1.0e-3);
            }
        }
    }
}

} // namespace rocks::retarget_property_tests_file
