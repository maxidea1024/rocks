#include "../../IkRig/Tests/IkTestRig.h"
#include "RetargetProbeStep.h"
#include "RetargetTestScene.h"
#include "RetargetUeReference.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// UE의 식을 옮긴 것과 무작위 뼈대와 pose에서 같은지 본다(Docs/Design/PoseRetarget 5.6절).
namespace rocks::retarget_ue_tests_file {

namespace {

using namespace rocks::retarget_test;

float RandomFloat(RandomStream& random, double low, double high) noexcept {
    return static_cast<float>(low + (high - low) * random.NextDouble01());
}

PelvisRetargetSettings RandomPelvis(RandomStream& random) noexcept {
    PelvisRetargetSettings settings;
    settings.blendToAbsolute = Vec3(RandomFloat(random, 0, 1), RandomFloat(random, 0, 1), 0.5f);
    settings.rotationAlpha = RandomFloat(random, 0, 1);
    settings.localRotationOffset = ik_test::RandomRotation(random);
    settings.globalRotationOffset = ik_test::RandomRotation(random);
    settings.translationAlpha = RandomFloat(random, 0, 1);
    settings.localOffset = Vec3(ik_test::RandomVector(random, 10.0));
    settings.globalOffset = Vec3(ik_test::RandomVector(random, 10.0));
    settings.scaleHorizontal = RandomFloat(random, 0.5, 2);
    settings.scaleVertical = RandomFloat(random, 0.5, 2);
    settings.blendToSource = RandomFloat(random, 0, 1);
    settings.blendToSourceWeights = Vec3(0.3f, RandomFloat(random, 0, 1), 1.0f);
    settings.floorConstraintWeight = RandomFloat(random, 0, 1);
    settings.sourceCrotchOffset = RandomFloat(random, 0, 20);
    settings.targetCrotchOffset = RandomFloat(random, 0, 20);
    settings.usesGroundFalloff = random.NextDouble01() < 0.5;
    settings.groundFalloffPercent = RandomFloat(random, 0.1, 1);
    settings.affectIkHorizontal = RandomFloat(random, 0, 1);
    settings.affectIkVertical = RandomFloat(random, 0, 1);
    return settings;
}

} // namespace

TEST(RetargetUe_PelvisMatches) {
    RandomStream random(81);
    uint32 lowered = 0;
    for (uint32 round = 0; round < 200; ++round) {
        const PelvisRetargetSettings settings = RandomPelvis(random);
        ProbeLog seen;
        RetargetScene scene;
        // 두 골반이 원점의 바로 위에 있지 않다. 어긋난 거리도 비율을 곱하면 달라진다.
        const Vec3d sourceAside = ik_test::RandomVector(random, 20.0);
        const Vec3d targetAside = ik_test::RandomVector(random, 20.0);
        const BodyShape source{
            .spineBones = 1, .axes = &random, .pelvis = Vec3d(sourceAside.x, sourceAside.y, 100)};
        const BodyShape target{.size = RandomFloat(random, 0.3, 2),
                               .spineBones = 1,
                               .axes = &random,
                               .pelvis = Vec3d(targetAside.x, targetAside.y, 100)};
        FillBody(scene.source, source);
        FillBody(scene.target, target);
        AddBodyChains(scene, source, target);
        scene.AddPelvis(settings);
        scene.AddStep(ProbeStep::Make(seen, scene.allocator));
        REQUIRE(scene.Bind());

        PoseBody(scene.source, random, 2.0, 70.0);
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        const uint32 from = scene.source.Find("pelvis");
        const uint32 to = scene.target.Find("pelvis");
        const Transform3d before = scene.source.ComponentOf(scene.source.reference.View())[from];
        const Transform3d now = scene.source.ComponentOf(scene.source.pose.View())[from];
        const UePelvis expected = MovePelvisLikeUe(
            settings, before, scene.target.ComponentOf(scene.target.reference.View())[to], now);
        lowered += now.translation.z <= before.translation.z ? 1 : 0;

        CHECK(ik_test::NearPoint(expected.position, scene.result[to].translation, 1.0e-3));
        CHECK(ik_test::NearRotation(expected.rotation, scene.result[to].rotation, 1.0e-4));
        CHECK(ik_test::NearPoint(expected.correction, seen.pelvis.correction, 1.0e-3));
        const double ratio = static_cast<double>(target.size);
        const double horizontal = static_cast<double>(settings.scaleHorizontal) * ratio;
        const Vec3d scale(horizontal, horizontal,
                          static_cast<double>(settings.scaleVertical) * ratio);
        CHECK(ik_test::NearPoint(scale, seen.pelvis.scale, 1.0e-5));
        const double follow = static_cast<double>(settings.affectIkHorizontal);
        CHECK(seen.pelvis.ikFollow ==
              Vec3d(follow, follow, static_cast<double>(settings.affectIkVertical)));
    }

    // 두 갈래를 모두 지난다.
    CHECK(lowered > 20 && lowered < 180);
}

// 범위를 벗어난 설정은 범위의 끝과 같다.
TEST(RetargetUe_PelvisSettingsAreClamped) {
    const float below = -0.75f;
    const float above = 1.75f;
    for (const bool isAbove : {false, true}) {
        const float odd = isAbove ? above : below;
        const float edge = isAbove ? 1.0f : 0.0f;
        // 바꾸는 값마다 한 번씩, 다른 값은 결과에 드러나게 둔다.
        for (uint32 field = 0; field < 13; ++field) {
            PelvisRetargetSettings base;
            base.blendToSource = 0.5f;
            base.floorConstraintWeight = 0.5f;
            base.sourceCrotchOffset = 10.0f;
            base.usesGroundFalloff = true;
            base.localOffset = Vec3(3, 4, 5);
            base.affectIkHorizontal = 0.5f;
            Vec3d results[2];
            Quatd rotations[2];
            RetargetPelvisMotion motions[2];
            for (uint32 round = 0; round < 2; ++round) {
                PelvisRetargetSettings settings = base;
                float* const values[] = {
                    &settings.rotationAlpha,          &settings.translationAlpha,
                    &settings.blendToSource,          &settings.floorConstraintWeight,
                    &settings.affectIkHorizontal,     &settings.affectIkVertical,
                    &settings.blendToSourceWeights.x, &settings.blendToSourceWeights.y,
                    &settings.blendToSourceWeights.z, &settings.blendToAbsolute.x,
                    &settings.blendToAbsolute.y,      &settings.blendToAbsolute.z,
                    &settings.groundFalloffPercent,
                };
                const bool isBlendToAbsolute = field >= 9 && field <= 11;
                const bool isFalloff = field == 12;
                // 절대 위치로는 1보다 더 갈 수 있다.
                const float limit = isBlendToAbsolute && isAbove ? odd
                                    : isFalloff && !isAbove      ? 0.1f
                                                                 : edge;
                *values[field] = round == 0 ? odd : limit;

                ProbeLog seen;
                RetargetScene scene;
                FillBody(scene.source, {});
                FillBody(scene.target, {.size = 0.6f});
                AddBodyChains(scene, {}, {});
                scene.AddPelvis(settings);
                scene.AddStep(ProbeStep::Make(seen, scene.allocator));
                REQUIRE(scene.Bind());
                const uint32 pelvis = scene.source.Find("pelvis");
                // 낮게 앉아, 기본 비율에서도 바닥에 맞추는 구간에 든다.
                scene.source.pose[pelvis].translation = Vec3(20, 30, isAbove ? 60.0f : 6.0f);
                scene.source.Turn(pelvis, Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 0.7));
                CHECK(scene.Run().rejectedStep == RetargetResult::None);
                const Transform3d& moved = scene.result[scene.target.Find("pelvis")];
                results[round] = moved.translation;
                rotations[round] = moved.rotation;
                motions[round] = seen.pelvis;
            }

            CHECK(results[0] == results[1]);
            CHECK(rotations[0] == rotations[1]);
            CHECK(motions[0].correction == motions[1].correction);
            CHECK(motions[0].ikFollow == motions[1].ikFollow);
        }
    }
}

TEST(RetargetUe_ChainsMatch) {
    RandomStream random(82);
    for (const RetargetRotationMode rotation :
         {RetargetRotationMode::Interpolated, RetargetRotationMode::OneToOne,
          RetargetRotationMode::OneToOneReversed, RetargetRotationMode::MatchChain,
          RetargetRotationMode::MatchScaledChain, RetargetRotationMode::CopyLocal}) {
        for (const RetargetTranslationMode translation :
             {RetargetTranslationMode::None, RetargetTranslationMode::StretchUniformly,
              RetargetTranslationMode::StretchNonUniformly}) {
            for (uint32 round = 0; round < 12; ++round) {
                RetargetChainSettings settings;
                settings.rotationMode = rotation;
                settings.translationMode = translation;
                // 세기는 0–1을 벗어나도 된다. 하나만 1이 아닌 때도 본다.
                if (round % 4 != 0) {
                    settings.rotationAlpha = RandomFloat(random, -0.4, 1.4);
                }

                if (round % 4 != 1) {
                    settings.translationAlpha = RandomFloat(random, -0.4, 1.4);
                }

                PelvisRetargetSettings pelvis;
                if (round % 2 != 0) {
                    pelvis = RandomPelvis(random);
                }

                const uint32 more = 2 + round % 6;
                const uint32 less = 2 + round % 3;
                const bool isLonger =
                    round % 4 >= 2 && rotation != RetargetRotationMode::OneToOneReversed;
                const BodyShape source{.spineBones = isLonger ? less : math::Max(more, less),
                                       .axes = &random,
                                       .lengths = &random};
                const BodyShape target{.size = RandomFloat(random, 0.4, 2),
                                       .spineBones = isLonger ? math::Max(more, less) : less,
                                       .neckBones = 2,
                                       .axes = &random,
                                       .lengths = &random};
                RetargetScene scene;
                FillBody(scene.source, source);
                FillBody(scene.target, target);
                AddBodyChains(scene, source, target);
                scene.AddPelvis(pelvis);
                scene.AddChainsWith(settings);
                REQUIRE(scene.Bind());
                CHECK(scene.binding->Issues().IsEmpty());

                PoseBody(scene.source, random, 0.8, 20.0);
                // 뼈도 늘인다.
                for (uint32 bone = 2; bone < scene.source.Count(); ++bone) {
                    scene.source.pose[bone].translation *= RandomFloat(random, 0.7, 1.4);
                }

                CHECK(scene.Run().rejectedStep == RetargetResult::None);
                const Array<Transform3d> expected = RetargetLikeUe(scene, pelvis, settings);
                REQUIRE(scene.ready);
                CHECK(NearPose(expected.View(), scene.result.View(), 2.0e-3, 1.0e-4));
            }
        }
    }
}

} // namespace rocks::retarget_ue_tests_file
