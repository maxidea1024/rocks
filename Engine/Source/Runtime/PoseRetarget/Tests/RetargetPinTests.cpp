#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/PinBoneStep.h"
#include "RetargetBoneScene.h"
#include "RetargetUeBones.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 한 본을 다른 본에 맞추는 step이다(Docs/Design/PoseRetarget 4.3절).
namespace rocks::retarget_pin_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr StringView FromBones[] = {"head", "hand_r", "root", "toe_l", "pelvis", "finger_l"};
constexpr StringView ToBones[] = {"hand_l", "root", "spine_1", "calf_r", "finger_r"};

struct PinScene : BoneScene {
    explicit PinScene(uint64 seed) noexcept : BoneScene(seed), settings(allocator) {
        // 루트의 부모는 메시의 원점이다. 루트의 뼈에도 길이가 있게 한다.
        source.reference[0].translation = Vec3(3, 4, 12);
        target.reference[0].translation = Vec3(-6, 2, 3);
    }

    void AddPin(StringView from, StringView to) noexcept {
        ready = ready && settings.pins.TryPushBack({Intern(from), Intern(to)}).IsOk();
    }

    bool BindPins() noexcept {
        AddBoneStep(PinBoneStep::Make(settings, allocator));
        return BindBones();
    }

    // pose는 이 짝을 옮기기 앞의 대상이다.
    Transform3d Expected(StringView from, StringView to, Span<const Transform3d> pose) noexcept {
        const bool readsSource = settings.fromSide == RetargetSide::Source;
        TestSkeleton& fromSkeleton = readsSource ? source : target;
        const RetargetSkeleton& fromRest = readsSource ? binding->Source() : binding->Target();
        const Array<Transform3d> sourceNow = SourceNow();
        const Span<const Transform3d> fromPose = readsSource ? sourceNow.View() : pose;
        const uint32 fromBone = fromSkeleton.Find(from);
        const uint32 toBone = target.Find(to);
        const int32 fromParent = fromSkeleton.parents[fromBone];
        const int32 toParent = target.parents[toBone];
        UePinInput input;
        input.from = fromPose[fromBone];
        input.fromRest = fromRest.PoseComponent(fromBone);
        input.to = pose[toBone];
        input.toRest = binding->Target().PoseComponent(toBone);
        if (fromParent >= 0) {
            input.fromParent = fromPose[static_cast<usize>(fromParent)];
            input.fromParentRest = fromRest.PoseComponent(static_cast<uint32>(fromParent));
        }

        if (toParent >= 0) {
            input.toParent = pose[static_cast<usize>(toParent)];
            input.toParentRest = binding->Target().PoseComponent(static_cast<uint32>(toParent));
        }

        return PinBoneLikeUe(input, settings);
    }

    PinBoneSettings settings;
};

bool NearTransform(const Transform3d& left, const Transform3d& right) noexcept {
    return ik_test::NearPoint(left.translation, right.translation, 2.0e-3) &&
           ik_test::NearRotation(left.rotation, right.rotation, 1.0e-4) &&
           ik_test::NearPoint(left.scale, right.scale, 1.0e-4);
}

} // namespace

TEST(RetargetPin_MatchesUe) {
    RandomStream random(900);
    uint32 compared = 0;
    for (uint32 round = 0; round < 160; ++round) {
        PinScene scene(9000 + round);
        PinBoneSettings& settings = scene.settings;
        settings.fromSide = round % 2 == 0 ? RetargetSide::Source : RetargetSide::Target;
        settings.movesChildren = round / 2 % 2 == 0;
        settings.rotationMode =
            round / 4 % 2 == 0 ? PinRotationMode::Rotation : PinRotationMode::RotationWithOffset;
        settings.translationMode = static_cast<PinTranslationMode>(round / 8 % 5);
        settings.copiesTranslation = random.NextDouble01() < 0.8;
        settings.copiesRotation = random.NextDouble01() < 0.8;
        settings.copiesScale = random.NextDouble01() < 0.8;
        settings.localOffset = Vec3(ik_test::RandomVector(random, 10.0));
        settings.globalOffset = Vec3(ik_test::RandomVector(random, 10.0));
        settings.localRotationOffset = ik_test::RandomRotation(random);
        settings.globalRotationOffset = ik_test::RandomRotation(random);
        settings.scaleOffset = Vec3::One() * static_cast<float>(0.5 + random.NextDouble01());
        const StringView from = FromBones[static_cast<usize>(random.NextDouble01() * 5.999)];
        const StringView to = ToBones[static_cast<usize>(random.NextDouble01() * 4.999)];
        // 가장 끝의 본에만 크기를 주면 뼈의 길이는 그대로다.
        scene.target.reference[scene.target.Find("finger_l")].scale = Vec3::One() * 1.5f;
        scene.TurnRetargetPoses();
        scene.AddPin(from, to);
        REQUIRE(scene.BindPins());
        const bool copiesAny = settings.copiesTranslation || settings.copiesRotation ||
                               (settings.copiesScale && settings.fromSide == RetargetSide::Target);
        // 원본에서 크기만 복사하게 적은 것은 알린다.
        CHECK(scene.binding->Issues().Size() == (!copiesAny && settings.copiesScale ? 1u : 0u));
        scene.PoseSource();
        CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
        CHECK(scene.binding->Steps().Size() == (copiesAny ? 4u : 3u));
        CHECK(NearTransform(scene.Expected(from, to, scene.before.View()), scene.After(to)));
        const int32 moved = static_cast<int32>(scene.target.Find(to));
        for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
            int32 above = static_cast<int32>(bone);
            while (above >= 0 && above != moved) {
                above = scene.target.parents[static_cast<usize>(above)];
            }

            if (static_cast<int32>(bone) == moved) {
                continue;
            }

            CHECK(above == moved && settings.movesChildren ? scene.FollowsParent(bone)
                                                           : scene.IsStill(bone));
            ++compared;
        }
    }

    CHECK(compared > 2000);
}

// 뒤의 짝은 앞의 짝이 옮긴 결과를 본다. 대상의 본에서는 크기도 온다.
TEST(RetargetPin_SeesTheEarlierPins) {
    PinScene scene(910);
    scene.target.reference[scene.target.Find("toe_r")].scale = Vec3::One() * 3.0f;
    scene.settings.scaleOffset = Vec3(1, 2, 1);
    scene.AddPin("toe_r", "finger_l");
    scene.AddPin("finger_l", "finger_r");
    REQUIRE(scene.BindPins());
    scene.PoseSource();
    (void)scene.RunBones();
    for (const StringView bone : {"finger_l", "finger_r"}) {
        CHECK(ik_test::NearPoint(scene.Before("toe_r").translation, scene.After(bone).translation,
                                 1.0e-3));
    }

    CHECK(ik_test::NearPoint(Vec3d(3, 6, 3), scene.After("finger_l").scale, 1.0e-4));
    CHECK(ik_test::NearPoint(Vec3d(3, 12, 3), scene.After("finger_r").scale, 1.0e-4));
}

// from의 뼈에 길이가 없으면 비율이 1이다.
TEST(RetargetPin_KeepsTheLengthOfAnEmptyBone) {
    for (const PinTranslationMode mode :
         {PinTranslationMode::BoneVectorScaleLength, PinTranslationMode::BoneVectorAddLength}) {
        PinScene scene(911);
        scene.source.reference[scene.source.Find("finger_l")].translation = Vec3::Zero();
        scene.settings.fromSide = RetargetSide::Source;
        scene.settings.translationMode = mode;
        scene.AddPin("finger_l", "finger_l");
        REQUIRE(scene.BindPins());
        scene.PoseSource();
        scene.source.pose[scene.source.Find("finger_l")].translation = Vec3(0, 5, 0);
        CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
        const double length =
            Distance(scene.After("finger_l").translation, scene.After("hand_l").translation);
        const double own =
            Distance(scene.Before("finger_l").translation, scene.Before("hand_l").translation);
        const double wanted = mode == PinTranslationMode::BoneVectorScaleLength ? 5.0 : own + 5.0;
        CHECK(math::Abs(length - wanted) < 1.0e-3);
    }
}

// 원본의 본에 적힌 크기는 쓰지 않는다. 떨어진 자리는 크기가 1인 본에서 잰다.
TEST(RetargetPin_IgnoresTheScaleOfTheSource) {
    PinScene scene(920);
    const uint32 from = scene.source.Find("finger_l");
    scene.source.reference[from].scale = Vec3::One() * 2.0f;
    scene.settings.fromSide = RetargetSide::Source;
    scene.settings.translationMode = PinTranslationMode::PositionWithOffset;
    scene.AddPin("finger_l", "finger_r");
    REQUIRE(scene.BindPins());
    CHECK(scene.binding->Issues().IsEmpty());
    scene.PoseSource();
    (void)scene.RunBones();
    const Transform3d rest = scene.binding->Source().PoseComponent(from);
    const Vec3d apart =
        scene.binding->Target().PoseComponent(scene.target.Find("finger_r")).translation -
        rest.translation;
    const Array<Transform3d> source = scene.SourceNow();
    const Transform3d& now = source[from];
    CHECK(ik_test::NearPoint(now.translation +
                                 now.rotation.RotateVector(rest.rotation.UnrotateVector(apart)),
                             scene.After("finger_r").translation, 2.0e-3));
}

// 원본의 가상 본은 볼 수 있다. 대상의 가상 본은 보지도 옮기지도 못한다.
TEST(RetargetPin_ReadsVirtualBonesOfTheSource) {
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        PinScene scene(912);
        const uint32 hand = scene.source.Find("hand_r");
        (void)scene.source.AddVirtual("VB grip", static_cast<int32>(hand));
        (void)scene.target.AddVirtual("VB grip", static_cast<int32>(scene.target.Find("hand_r")));
        scene.settings.fromSide = side;
        scene.AddPin("VB grip", "finger_l");
        scene.AddPin("head", "VB grip");
        REQUIRE(scene.BindPins());
        const uint32 refused = side == RetargetSide::Source ? 1 : 2;
        CHECK(scene.CountIssues(Issue::VirtualBone, "VB grip") == refused);
        CHECK(scene.binding->Issues().Size() == refused);
        scene.PoseSource();
        CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
        if (side == RetargetSide::Target) {
            CHECK(scene.IsStill("finger_l"));
            continue;
        }

        CHECK(ik_test::NearPoint(scene.SourceNow()[hand].translation,
                                 scene.After("finger_l").translation, 1.0e-3));
    }
}

TEST(RetargetPin_ReportsWhatItCannotUse) {
    PinScene scene(913);
    scene.target.reference[scene.target.Find("finger_l")].scale = Vec3::Zero();
    scene.settings.translationMode = PinTranslationMode::PositionWithOffset;
    scene.AddPin("tail", "hand_l");
    scene.AddPin("hand_l", "wing");
    scene.AddPin("finger_l", "hand_r");
    REQUIRE(scene.BindPins());
    CHECK(scene.CountIssues(Issue::MissingBone, "tail") == 1);
    CHECK(scene.CountIssues(Issue::MissingBone, "wing") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "finger_l") == 1);
    CHECK(scene.binding->Issues().Size() == 3);
    CHECK(scene.binding->Steps().Size() == 3);

    // 찾은 쪽을 알린다.
    PinScene source(914);
    source.settings.fromSide = RetargetSide::Source;
    source.AddPin("tail", "hand_l");
    REQUIRE(source.BindPins());
    CHECK(source.binding->Issues()[0].side == RetargetSide::Source);

    // 크기가 0인 본도 자리와 회전은 있다.
    PinScene flat(918);
    flat.target.reference[flat.target.Find("finger_l")].scale = Vec3::Zero();
    flat.settings.copiesScale = false;
    flat.AddPin("finger_l", "finger_r");
    REQUIRE(flat.BindPins());
    CHECK(flat.binding->Issues().IsEmpty());
    flat.PoseSource();
    (void)flat.RunBones();
    CHECK(ik_test::NearPoint(flat.Before("finger_l").translation,
                             flat.After("finger_r").translation, 1.0e-3));

    // 자리를 복사하지 않으면 붙일 자리도 필요 없다.
    PinScene turned(921);
    turned.target.reference[turned.target.Find("finger_l")].scale = Vec3::Zero();
    turned.settings.copiesTranslation = false;
    turned.settings.copiesScale = false;
    turned.settings.translationMode = PinTranslationMode::PositionWithOffset;
    turned.AddPin("finger_l", "finger_r");
    REQUIRE(turned.BindPins());
    CHECK(turned.binding->Issues().IsEmpty());
    turned.PoseSource();
    (void)turned.RunBones();
    CHECK(ik_test::NearRotation(turned.Before("finger_l").rotation,
                                turned.After("finger_r").rotation, 1.0e-4));

    // 원본에는 복사할 크기가 없다. 끈 것은 알리지 않는다.
    for (const bool copiesScale : {true, false}) {
        PinScene still(919);
        still.settings.fromSide = RetargetSide::Source;
        still.settings.copiesTranslation = false;
        still.settings.copiesRotation = false;
        still.settings.copiesScale = copiesScale;
        still.AddPin("head", "hand_l");
        REQUIRE(still.BindPins());
        CHECK(still.CountIssues(Issue::InvalidSetting, "") == (copiesScale ? 1u : 0u));
        CHECK(still.binding->Issues().Size() == (copiesScale ? 1u : 0u));
        CHECK(still.binding->Steps().Size() == 3);
    }

    for (uint32 field = 0; field < 5; ++field) {
        PinScene invalid(915);
        PinBoneSettings& settings = invalid.settings;
        const Vec3 bad(0, NotANumber, 0);
        settings.localOffset = field == 0 ? bad : Vec3::Zero();
        settings.globalOffset = field == 1 ? bad : Vec3::Zero();
        settings.scaleOffset = field == 2 ? bad : Vec3::One();
        settings.localRotationOffset = field == 3 ? Quatd(0, 0, 0, 0) : Quatd::Identity();
        settings.globalRotationOffset = field == 4 ? Quatd(0, 0, 0, 0) : Quatd::Identity();
        invalid.AddPin("head", "hand_l");
        REQUIRE(invalid.BindPins());
        CHECK(invalid.CountIssues(Issue::InvalidSetting, "") == 1);
        CHECK(invalid.binding->Issues().Last().isResting);
    }
}

TEST(RetargetPin_SkipsBonesTheLodLeavesOut) {
    PinScene scene(916);
    scene.AddPin("finger_l", "finger_r");
    scene.AddPin("head", "toe_l");
    REQUIRE(scene.BindPins());
    scene.PoseSource();
    for (const StringView gone : {"finger_l", "toe_l"}) {
        CHECK(scene.RunBones({&gone, 1}).rejectedStep == RetargetResult::None);
        CHECK(scene.IsStill("finger_r") == (gone == StringView("finger_l")));
        CHECK(scene.IsStill("foot_l"));
    }
}

TEST(RetargetPin_FailsWithoutMemory) {
    PinScene scene(917);
    scene.AddPin("head", "hand_l");
    const auto make = [&](Allocator& allocator) noexcept {
        return PinBoneStep::Make(scene.settings, allocator).Error();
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

} // namespace rocks::retarget_pin_tests_file
