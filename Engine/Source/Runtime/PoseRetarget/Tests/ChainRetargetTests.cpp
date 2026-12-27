#include "../../IkRig/Tests/IkTestRig.h"
#include "RetargetTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// UE와 다르게 한 곳과 끝의 경우다(Docs/Design/PoseRetarget 1.5절, 3장). 같은 곳은 RetargetUeTests가
// 본다.
namespace rocks::chain_retarget_tests_file {

namespace {

using namespace rocks::retarget_test;

constexpr double Near = 1.0e-3;
constexpr double NearAngle = 1.0e-4;

RetargetChainSettings With(RetargetRotationMode rotation,
                           RetargetTranslationMode translation) noexcept {
    RetargetChainSettings settings;
    settings.rotationMode = rotation;
    settings.translationMode = translation;
    return settings;
}

struct ChainScene : RetargetScene {
    ChainScene(const BodyShape& sourceShape, const BodyShape& targetShape,
               const RetargetChainSettings& settings,
               const PelvisRetargetSettings& pelvis = {}) noexcept {
        FillBody(source, sourceShape);
        FillBody(target, targetShape);
        AddBodyChains(*this, sourceShape, targetShape);
        AddPelvis(pelvis);
        AddChainsWith(settings);
        ready = Bind();
    }

    Vec3d SourceAt(StringView bone) noexcept {
        return source.ComponentOf(source.pose.View())[source.Find(bone)].translation;
    }

    Vec3d At(StringView bone) noexcept {
        return result[target.Find(bone)].translation;
    }

    bool IsRest(StringView name) noexcept {
        const uint32 bone = target.Find(name);
        return Distance(local[bone].translation, target.reference[bone].translation) < 1.0e-3f &&
               ik_test::NearRotation(Quatd(local[bone].rotation),
                                     Quatd(target.reference[bone].rotation), NearAngle);
    }
};

Quatd TurnX(double angle) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d::UnitX(), angle);
}

Quatd TurnZ(double angle) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), angle);
}

constexpr RetargetRotationMode RotationModes[] = {
    RetargetRotationMode::Interpolated,
    RetargetRotationMode::OneToOne,
    RetargetRotationMode::OneToOneReversed,
    RetargetRotationMode::MatchChain,
    RetargetRotationMode::MatchScaledChain,
    RetargetRotationMode::CopyLocal,
    RetargetRotationMode::None,
};

} // namespace

// 부모를 덜 돌렸어도 사슬은 부모에서 본 모양을 지킨다. 원본의 자리를 그대로 쓰는 두 방식은 뺀다.
TEST(ChainRetarget_KeepsTheShapeWhenTheParentStays) {
    SystemAllocator memory;
    RandomStream random(91);
    for (const RetargetRotationMode rotation : RotationModes) {
        for (const RetargetTranslationMode translation :
             {RetargetTranslationMode::None, RetargetTranslationMode::StretchUniformly,
              RetargetTranslationMode::StretchNonUniformly,
              RetargetTranslationMode::OrientAndScale}) {
            const RandomStream start = random;
            Array<Transform3f> whole(memory);
            for (const float alpha : {1.0f, 0.5f, 0.0f}) {
                random = start;
                PelvisRetargetSettings pelvis;
                pelvis.rotationAlpha = alpha;
                pelvis.translationAlpha = alpha;
                ChainScene scene({.spineBones = 4, .axes = &random},
                                 {.size = 1.3f, .axes = &random, .lengths = &random},
                                 With(rotation, translation), pelvis);
                REQUIRE(scene.ready);
                PoseBody(scene.source, random, 0.8, 20.0);
                scene.source.Turn(scene.source.Find("pelvis"), TurnZ(1.5));
                (void)scene.Run();
                const uint32 bone = scene.target.Find("pelvis");
                if (alpha == 1.0f) {
                    REQUIRE(whole.TryAppend(scene.local.View()));
                    continue;
                }

                CHECK(!ik_test::NearRotation(Quatd(whole[bone].rotation),
                                             Quatd(scene.local[bone].rotation), 0.01));
                for (uint32 other = bone + 1; other < scene.target.Count(); ++other) {
                    CHECK(Distance(whole[other].translation, scene.local[other].translation) <
                          1.0e-3f);
                    CHECK(ik_test::NearRotation(Quatd(whole[other].rotation),
                                                Quatd(scene.local[other].rotation), 3.0e-4));
                }
            }
        }
    }
}

// 회전 None은 리타깃 pose의 모양으로 대상의 부모를 따라간다. 꺼진 사슬과 세기 0도 같다.
TEST(ChainRetarget_NoneFollowsTheTargetParent) {
    RandomStream random(92);
    RetargetChainSettings disabled;
    disabled.isEnabled = false;
    disabled.translationMode = RetargetTranslationMode::Absolute;
    RetargetChainSettings faint;
    faint.rotationAlpha = 0.0f;
    faint.translationAlpha = 0.0f;
    faint.translationMode = RetargetTranslationMode::GloballyScaled;
    for (const RetargetChainSettings& settings :
         {With(RetargetRotationMode::None, RetargetTranslationMode::None), disabled, faint}) {
        ChainScene scene({.spineBones = 4, .axes = &random}, {.axes = &random, .lengths = &random},
                         settings);
        REQUIRE(scene.ready);
        PoseBody(scene.source, random, 0.8, 20.0);
        (void)scene.Run();
        CHECK(!scene.IsRest("pelvis"));
        for (const StringView bone : {"spine_0", "spine_2", "neck_0", "head", "clavicle_l",
                                      "hand_r", "thigh_l", "toe_r", "finger_l"}) {
            CHECK(scene.IsRest(bone));
        }
    }
}

// 남는 앞쪽 본은 어느 위치 방식에서도 부모를 따라간다.
TEST(ChainRetarget_ReversedLeadingBonesFollowTheParent) {
    for (const RetargetTranslationMode translation :
         {RetargetTranslationMode::None, RetargetTranslationMode::GloballyScaled,
          RetargetTranslationMode::Absolute}) {
        ChainScene scene({.spineBones = 2}, {.spineBones = 5},
                         With(RetargetRotationMode::OneToOneReversed, translation));
        REQUIRE(scene.ready);
        const Quatd whole = TurnZ(1.0);
        scene.source.Turn(scene.source.Find("pelvis"), whole);
        scene.source.pose[1].translation += Vec3(30, 0, 0);
        scene.source.Turn(scene.source.Find("spine_0"), TurnX(0.3));
        scene.source.Turn(scene.source.Find("spine_1"), TurnX(0.2));
        (void)scene.Run();
        for (const StringView bone : {"spine_0", "spine_1", "spine_2"}) {
            CHECK(scene.IsRest(bone));
            CHECK(ik_test::NearRotation(scene.result[scene.target.Find(bone)].rotation, whole,
                                        NearAngle));
        }

        CHECK(ik_test::NearRotation(scene.result[scene.target.Find("spine_3")].rotation,
                                    whole * TurnX(0.3), NearAngle));
        CHECK(ik_test::NearRotation(scene.result[scene.target.Find("spine_4")].rotation,
                                    whole * TurnX(0.5), NearAngle));
        if (translation == RetargetTranslationMode::None) {
            CHECK(scene.IsRest("spine_3") == false);
        } else {
            CHECK(ik_test::NearPoint(scene.At("spine_3"), scene.SourceAt("spine_0"), Near));
            CHECK(ik_test::NearPoint(scene.At("spine_4"), scene.SourceAt("spine_1"), Near));
        }
    }
}

// 대상의 부모와 상관없이 원본의 실제 자리다. 회전 None도 한 점에 모이지 않는다.
TEST(ChainRetarget_UsesTheRealSourcePositions) {
    RandomStream random(93);
    for (const RetargetRotationMode rotation :
         {RetargetRotationMode::Interpolated, RetargetRotationMode::OneToOne,
          RetargetRotationMode::OneToOneReversed, RetargetRotationMode::CopyLocal,
          RetargetRotationMode::None}) {
        for (const bool isScaled : {false, true}) {
            PelvisRetargetSettings pelvis;
            pelvis.rotationAlpha = 0.3f;
            pelvis.translationAlpha = 0.0f;
            pelvis.scaleHorizontal = 0.5f;
            const float size = 0.6f;
            ChainScene scene({.axes = &random}, {.size = size, .axes = &random},
                             With(rotation, isScaled ? RetargetTranslationMode::GloballyScaled
                                                     : RetargetTranslationMode::Absolute),
                             pelvis);
            REQUIRE(scene.ready);
            PoseBody(scene.source, random, 0.8, 40.0);
            (void)scene.Run();
            const double ratio = static_cast<double>(size);
            const Vec3d scale = isScaled ? Vec3d(0.5 * ratio, 0.5 * ratio, ratio) : Vec3d::One();
            for (const StringView bone : {"spine_0", "spine_1", "spine_2", "head", "clavicle_l",
                                          "upperarm_r", "hand_l", "foot_l", "toe_r"}) {
                CHECK(ik_test::NearPoint(scene.At(bone), scene.SourceAt(bone) * scale, Near));
            }
        }
    }
}

// 원본의 뼈가 늘지 않았으면 원본의 방향을 따라도 뼈의 길이를 지키고 부모와 함께 돈다. 두 몸의 팔이
// 다른 쪽을 보아도 그렇다.
TEST(ChainRetarget_OrientedBonesTurnWithTheParent) {
    SystemAllocator memory;
    RandomStream random(94);
    for (uint32 round = 0; round < 10; ++round) {
        Array<Transform3d> kept(memory);
        const RandomStream start = random;
        for (const RetargetTranslationMode translation :
             {RetargetTranslationMode::None, RetargetTranslationMode::OrientAndScale}) {
            random = start;
            ChainScene scene({.axes = &random},
                             {.size = 0.7f,
                              .hasTwist = round % 2 != 0,
                              .axes = &random,
                              .lengths = &random,
                              .armDrop = 0.9},
                             With(RetargetRotationMode::OneToOne, translation));
            REQUIRE(scene.ready);
            PoseBody(scene.source, random, 1.2, 30.0);
            (void)scene.Run();
            if (translation == RetargetTranslationMode::None) {
                REQUIRE(kept.TryAppend(scene.result.View()));
                continue;
            }

            // 비틀림 본이 있으면 팔의 본 수가 달라 가장 가까운 본을 보므로 팔은 비교하지 않는다.
            for (const StringView name : {"spine_0", "spine_1", "spine_2", "head", "thigh_l",
                                          "calf_l", "toe_l", "foot_r"}) {
                const uint32 bone = scene.target.Find(name);
                CHECK(ik_test::NearPoint(kept[bone].translation, scene.result[bone].translation,
                                         Near));
            }

            if (round % 2 == 0) {
                CHECK(NearPose(kept.View(), scene.result.View(), Near, NearAngle));
            }
        }
    }
}

// 늘어난 만큼 대상의 뼈도 늘고, 짧은 뼈에는 늘어난 거리를 더한다.
TEST(ChainRetarget_OrientedBonesStretch) {
    // 대상의 뼈만 짧아도 늘어난 거리를 더한다.
    {
        RetargetScene scene;
        FillBody(scene.source, {});
        FillBody(scene.target, {});
        const uint32 bone = scene.target.Find("calf_l");
        scene.source.reference[bone].translation = Vec3(0, 0, -40);
        scene.source.ResetPose();
        scene.target.reference[bone].translation = Vec3(0, 0, -0.08f);
        AddBodyChains(scene, {}, {});
        scene.AddPelvis();
        scene.AddChainsWith(
            With(RetargetRotationMode::Interpolated, RetargetTranslationMode::OrientAndScale));
        REQUIRE(scene.Bind());
        scene.source.pose[bone].translation = Vec3(0, 0, -50);
        (void)scene.Run();
        CHECK(Distance(scene.local[bone].translation, Vec3(0, 0, -10.08f)) < 1.0e-3f);
    }

    for (const bool isShort : {false, true}) {
        RetargetScene scene;
        const BodyShape shape;
        const BodyShape small{.size = 0.5f};
        FillBody(scene.source, shape);
        FillBody(scene.target, small);
        const uint32 calf = scene.source.Find("calf_l");
        const uint32 foot = scene.source.Find("foot_l");
        if (isShort) {
            // 길이가 0.1cm 이하면 비율을 쓰지 않는다.
            scene.source.reference[calf].translation = Vec3(0, 0, -0.08f);
            scene.source.ResetPose();
        }

        AddBodyChains(scene, shape, small);
        scene.AddPelvis();
        scene.AddChainsWith(
            With(RetargetRotationMode::Interpolated, RetargetTranslationMode::OrientAndScale));
        REQUIRE(scene.Bind());
        scene.source.pose[calf].translation = Vec3(0, 0, isShort ? -10.08f : -66.0f);
        (void)scene.Run();
        const Array<Transform3d> before = scene.target.ComponentOf(scene.target.reference.View());
        const uint32 thigh = scene.target.Find("thigh_l");
        if (isShort) {
            CHECK(ik_test::NearPoint(scene.result[calf].translation,
                                     before[calf].translation + Vec3d(0, 0, -10), Near));
        } else {
            const double original = Vec3d(scene.source.reference[calf].translation).Length();
            const double rest = Distance(before[thigh].translation, before[calf].translation);
            CHECK(math::Abs(
                      Distance(scene.result[thigh].translation, scene.result[calf].translation) -
                      rest * 66.0 / original) < Near);
        }

        // 다음 뼈는 늘지 않았다.
        CHECK(math::Abs(Distance(scene.result[calf].translation, scene.result[foot].translation) -
                        Distance(before[calf].translation, before[foot].translation)) < Near);
    }
}

// 시작 본의 뼈는 사슬 밖이라 늘지 않는다. 본이 하나인 대상 사슬도 그렇다.
TEST(ChainRetarget_DoesNotStretchTheStartBone) {
    for (const RetargetTranslationMode translation :
         {RetargetTranslationMode::StretchUniformly,
          RetargetTranslationMode::StretchNonUniformly}) {
        RetargetScene scene;
        FillBody(scene.source, {});
        FillBody(scene.target, {});
        scene.AddChain(RetargetSide::Source, "arm", "upperarm_l", "hand_l");
        scene.AddChain(RetargetSide::Target, "arm", "upperarm_l", "hand_l");
        scene.AddChain(RetargetSide::Target, "single", "upperarm_r", "upperarm_r");
        scene.Map("arm", "arm");
        scene.Map("single", "arm");
        scene.AddChainsWith(With(RetargetRotationMode::Interpolated, translation));
        REQUIRE(scene.Bind());
        for (const StringView bone : {"upperarm_l", "lowerarm_l", "hand_l"}) {
            scene.source.pose[scene.source.Find(bone)].translation *= 2.0f;
        }

        (void)scene.Run();
        const auto stretchOf = [&](StringView name) noexcept {
            const uint32 bone = scene.target.Find(name);
            return scene.local[bone].translation.Length() /
                   scene.target.reference[bone].translation.Length();
        };
        CHECK(math::Abs(stretchOf("upperarm_l") - 1.0f) < 1.0e-4f);
        CHECK(math::Abs(stretchOf("lowerarm_l") - 2.0f) < 1.0e-4f);
        CHECK(math::Abs(stretchOf("hand_l") - 2.0f) < 1.0e-4f);
        CHECK(math::Abs(stretchOf("upperarm_r") - 1.0f) < 1.0e-4f);
    }
}

// 기준 pose에 크기가 있는 뼈대도 메시 공간에서 같은 곳에 놓인다. 크기는 그대로다.
TEST(ChainRetarget_KeepsTheReferenceScale) {
    SystemAllocator memory;
    RandomStream random(95);
    for (const RetargetRotationMode rotation : RotationModes) {
        for (const RetargetTranslationMode translation :
             {RetargetTranslationMode::None, RetargetTranslationMode::GloballyScaled,
              RetargetTranslationMode::Absolute, RetargetTranslationMode::StretchUniformly,
              RetargetTranslationMode::StretchNonUniformly,
              RetargetTranslationMode::OrientAndScale}) {
            const RandomStream start = random;
            Array<Transform3d> plain(memory);
            for (const bool isScaled : {false, true}) {
                random = start;
                RetargetScene scene;
                const BodyShape from{.axes = &random};
                const BodyShape to{.size = 0.8f, .axes = &random, .lengths = &random};
                FillBody(scene.source, from);
                FillBody(scene.target, to);
                const uint32 upper = scene.target.Find("upperarm_l");
                if (isScaled) {
                    // 미터로 만든 메시처럼 root가 100배이고, 팔 하나는 두 배다.
                    for (TestSkeleton* const skeleton : {&scene.source, &scene.target}) {
                        skeleton->reference[0].scale = Vec3(100, 100, 100);
                        skeleton->reference[1].translation /= 100.0f;
                        skeleton->reference[2].scale = Vec3(0.01f, 0.01f, 0.01f);
                        skeleton->reference[2].translation /= 100.0f;
                        for (const StringView leg : {"thigh_l", "thigh_r"}) {
                            const uint32 bone = skeleton->Find(leg);
                            skeleton->reference[bone].translation /= 100.0f;
                            skeleton->reference[bone].scale = Vec3(0.01f, 0.01f, 0.01f);
                        }

                        skeleton->reference[upper].scale = Vec3(2, 2, 2);
                        skeleton->reference[upper + 1].translation /= 2.0f;
                        skeleton->reference[upper + 1].scale = Vec3(0.5f, 0.5f, 0.5f);
                        skeleton->ResetPose();
                    }
                }

                AddBodyChains(scene, from, to);
                scene.AddPelvis();
                scene.AddChainsWith(With(rotation, translation));
                REQUIRE(scene.Bind());
                for (uint32 bone = 1; bone < scene.source.Count(); ++bone) {
                    const Vec3d axis =
                        ik_test::RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX());
                    scene.source.Turn(bone, Quatd::FromUnitAxisAngle(axis, 0.6));
                }

                (void)scene.Run();
                if (!isScaled) {
                    REQUIRE(plain.TryAppend(scene.result.View()));
                    continue;
                }

                CHECK(NearPose(plain.View(), scene.result.View(), 2.0e-3, 2.0e-4));
                for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
                    CHECK(Distance(scene.local[bone].scale, scene.target.reference[bone].scale) <=
                          1.0e-4f * scene.target.reference[bone].scale.x);
                }
            }
        }
    }
}

// 부모가 없는 본에서 시작하는 사슬이다.
TEST(ChainRetarget_StartsAtTheFirstBone) {
    for (const RetargetRotationMode rotation : RotationModes) {
        RetargetScene scene;
        FillBody(scene.source, {});
        FillBody(scene.target, {});
        scene.AddChain(RetargetSide::Source, "all", "root", "spine_2");
        scene.AddChain(RetargetSide::Target, "all", "root", "spine_2");
        scene.Map("all", "all");
        scene.AddChainsWith(With(rotation, RetargetTranslationMode::OrientAndScale));
        REQUIRE(scene.Bind());
        scene.source.Turn(0, TurnZ(0.5));
        scene.source.pose[0].translation = Vec3(10, 20, 30);
        scene.source.Turn(1, TurnX(0.5));
        (void)scene.Run();
        const bool isNone = rotation == RetargetRotationMode::None;
        CHECK(ik_test::NearRotation(scene.result[0].rotation,
                                    isNone ? Quatd::Identity() : TurnZ(0.5), NearAngle));
        CHECK(isNone ||
              ik_test::NearRotation(scene.result[4].rotation, TurnZ(0.5) * TurnX(0.5), NearAngle));
    }
}

// 길이가 없는 사슬끼리, 또는 길이 없는 원본을 보아도 유한한 값이 나온다.
TEST(ChainRetarget_HandlesChainsWithoutLength) {
    for (const RetargetRotationMode rotation : RotationModes) {
        for (const RetargetTranslationMode translation :
             {RetargetTranslationMode::None, RetargetTranslationMode::StretchUniformly,
              RetargetTranslationMode::StretchNonUniformly,
              RetargetTranslationMode::OrientAndScale}) {
            for (const bool isTargetFlat : {false, true}) {
                RetargetScene scene;
                const BodyShape from{.spineBones = 4};
                const BodyShape to{.spineBones = 3};
                FillBody(scene.source, from);
                FillBody(scene.target, to);
                for (TestSkeleton* const skeleton : {&scene.source, &scene.target}) {
                    for (const StringView name : {"spine_1", "spine_2"}) {
                        if (skeleton == &scene.source || isTargetFlat) {
                            skeleton->reference[skeleton->Find(name)].translation = Vec3::Zero();
                        }
                    }

                    skeleton->ResetPose();
                }

                scene.source.reference[scene.source.Find("spine_3")].translation = Vec3::Zero();
                scene.source.ResetPose();
                AddBodyChains(scene, from, to);
                scene.AddPelvis();
                scene.AddChainsWith(With(rotation, translation));
                REQUIRE(scene.Bind());
                scene.source.Turn(scene.source.Find("spine_0"), TurnX(0.3));
                scene.source.Turn(scene.source.Find("spine_3"), TurnX(0.3));
                CHECK(scene.Run().rejectedStep == RetargetResult::None);
                for (const Transform3f& bone : scene.local) {
                    CHECK(bone.translation.IsFinite() && bone.rotation.IsFinite());
                }

                // 앞에서부터 짝지으면 원본의 마지막 본을 보지 않는다. 나머지는 끝까지 그대로 간다.
                CHECK(rotation == RetargetRotationMode::None ||
                      rotation == RetargetRotationMode::OneToOne ||
                      ik_test::NearRotation(scene.result[scene.target.Find("spine_2")].rotation,
                                            TurnX(0.6), NearAngle));
            }
        }
    }
}

// 적지 않은 사슬은 기본 설정이고, 이름을 적은 사슬만 그 설정이다.
TEST(ChainRetarget_AppliesSettingsByName) {
    RetargetScene scene;
    FillBody(scene.source, {});
    FillBody(scene.target, {});
    AddBodyChains(scene, {}, {});
    // 같은 사슬을 두 번 적으면 앞의 것이다.
    RetargetChainSettings settings[3];
    settings[2].chain = scene.Intern("arm_r");
    settings[0].chain = scene.Intern("nothing");
    settings[0].isEnabled = false;
    settings[1].chain = scene.Intern("arm_r");
    settings[1].isEnabled = false;
    scene.AddChains(settings);
    REQUIRE(scene.Bind());
    CHECK(scene.binding->Issues().IsEmpty());
    for (const StringView bone : {"upperarm_l", "upperarm_r"}) {
        scene.source.Turn(scene.source.Find(bone), TurnX(0.4));
    }

    (void)scene.Run();
    CHECK(ik_test::NearRotation(scene.result[scene.target.Find("hand_l")].rotation, TurnX(0.4),
                                NearAngle));
    CHECK(ik_test::NearRotation(scene.result[scene.target.Find("hand_r")].rotation,
                                Quatd::Identity(), NearAngle));
}

// 루트의 사슬을 돌려도 골반 step이 이미 놓은 골반은 제자리에 있고, 사슬에 없는 다른 본은 따라간다.
TEST(ChainRetarget_KeepsThePlacedPelvis) {
    enum class Pelvis {
        Placed,
        NotPlaced,
        InTheChain,
        LeftOut
    };
    using enum Pelvis;
    for (const Pelvis kind : {Placed, NotPlaced, InTheChain, LeftOut}) {
        RetargetScene scene;
        for (TestSkeleton* const skeleton : {&scene.source, &scene.target}) {
            FillBody(*skeleton, {});
            (void)skeleton->Add("ik_root", 0, Vec3(10, 0, 0));
        }

        AddBodyChains(scene, {}, {});
        for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
            scene.AddChain(side, "base", "root", kind == InTheChain ? "pelvis" : "root");
        }

        scene.Map("base", "base");
        if (kind != NotPlaced) {
            scene.AddPelvis();
        }

        scene.AddChains();
        REQUIRE(scene.Bind());
        const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 1.0);
        scene.source.Turn(0, turn);
        const Array<Transform3f> component = scene.source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
            scene.local[bone] = scene.binding->Target().PoseLocal()[bone];
        }

        const uint16 root = 0;
        const RetargetResult answer =
            kind == LeftOut
                ? scene.runner.Run(input, scene.local.View(), Span<const uint16>(&root, 1))
                : scene.runner.Run(input, scene.local.View());
        CHECK(answer.rejectedStep == RetargetResult::None);
        scene.result = scene.target.ComponentOf(scene.local.View());
        CHECK(ik_test::NearRotation(turn, scene.result[0].rotation, 1.0e-4));
        // 골반을 놓았으면 원본의 자리다. 놓지 않았거나 사슬에 있으면 루트에 붙어 돈다. 같은 메시라
        // 셋 다 원본과 같다.
        const Array<Transform3d> wanted = scene.source.ComponentOf(scene.source.pose.View());
        CHECK(NearPose(wanted.View(), scene.result.View(), 2.0e-3, 1.0e-4));
    }
}

// 골반이 사슬에 있으면 뒤에 도는 사슬이 정한다.
TEST(ChainRetarget_MovesThePelvisOfAChain) {
    RetargetScene scene;
    FillBody(scene.source, {});
    FillBody(scene.target, {});
    AddBodyChains(scene, {}, {});
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        scene.AddChain(side, "base", "root", "pelvis");
    }

    scene.Map("base", "base");
    scene.AddPelvis();
    RetargetChainSettings rest;
    rest.chain = scene.Intern("base");
    rest.rotationAlpha = 0.0f;
    scene.AddChains({&rest, 1});
    REQUIRE(scene.Bind());
    const uint32 pelvis = scene.source.Find("pelvis");
    scene.source.Turn(pelvis, Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 1.0));
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    CHECK(ik_test::NearRotation(Quatd::Identity(), scene.result[pelvis].rotation, 1.0e-4));
}

} // namespace rocks::chain_retarget_tests_file
