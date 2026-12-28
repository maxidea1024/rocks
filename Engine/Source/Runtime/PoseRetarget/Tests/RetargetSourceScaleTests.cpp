#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/PinBoneStep.h"
#include "../Private/StretchChainStep.h"
#include "RetargetBoneScene.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 원본의 크기를 바꿔 옮긴다(Docs/Design/PoseRetarget 4.4절).
namespace rocks::retarget_source_scale_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();

// 원본의 길이와 자리를 모두 보는 장면이다.
struct ScaleScene : BoneScene {
    explicit ScaleScene(uint64 seed) noexcept : BoneScene(seed) {
        source.reference[0].translation = Vec3(12, -7, 5);
        // 기준 pose의 본에 크기가 있어도 같다.
        if (seed % 2 != 0) {
            source.reference[source.Find("spine_1")].scale = Vec3(1.3f, 1.3f, 1.3f);
            source.reference[source.Find("thigh_l")].scale = Vec3(0.7f, 0.7f, 0.7f);
        }

        TurnRetargetPoses();
        Rig(RetargetSide::Source).pose.pelvisOffset = Vec3(1, 2, -3);
        StretchChainStepSettings stretch(allocator);
        StretchChainSettings arm;
        arm.chain = Intern("arm_l");
        arm.isEnabled = true;
        arm.matchSourceLength = 1.0f;
        ready = ready && stretch.chains.TryPushBack(arm).IsOk();
        AddBoneStep(StretchChainStep::Make(stretch, allocator));
        PinBoneSettings pin(allocator);
        pin.fromSide = RetargetSide::Source;
        ready = ready && pin.pins.TryPushBack({Intern("head"), Intern("hand_r")}).IsOk();
        AddBoneStep(PinBoneStep::Make(pin, allocator));
    }

    // 원본의 메시를 center를 중심으로 바꾼다. 연결하기 전에 부른다.
    void ScaleMesh(const Vec3d& center, double factor) noexcept {
        for (uint32 bone = 0; bone < source.Count(); ++bone) {
            Vec3& local = source.reference[bone].translation;
            local = Vec3(source.parents[bone] < 0 ? center + (Vec3d(local) - center) * factor
                                                  : Vec3d(local) * factor);
        }

        Rig(RetargetSide::Source).pose.pelvisOffset *= static_cast<float>(factor);
    }
};

Vec3d CenterOf(const RetargetSourceScale& scale, const Vec3d& bone) noexcept {
    if (scale.pivot == RetargetScalePivot::Origin) {
        return Vec3d::Zero();
    }

    return Vec3d(bone.x, bone.y, scale.isPivotOnFloor ? 0.0 : bone.z);
}

} // namespace

// 크기를 바꾼 메시와 pose를 손으로 만들어 견준다. 값이 없는 본도 같다.
TEST(RetargetSourceScale_ActsLikeAScaledMesh) {
    for (uint32 round = 0; round < 48; ++round) {
        ScaleScene scaled(14000 + round);
        ScaleScene expected(14000 + round);
        RetargetSourceScale& scale = scaled.retarget->sourceScale;
        scale.scale = static_cast<float>(0.2 + 2.5 * scaled.random.NextDouble01());
        scale.pivot = round % 3 == 0 ? RetargetScalePivot::Origin : RetargetScalePivot::Bone;
        scale.isPivotOnFloor = round % 2 == 0;
        const StringView pivot = round % 3 == 1 ? "root" : "calf_l";
        // 비우면 루트다.
        scale.pivotBone = round % 3 == 1 ? Name{} : scaled.Intern(pivot);
        const double factor = static_cast<double>(scale.scale);
        REQUIRE(scaled.BindBones());
        CHECK(scaled.binding->Issues().IsEmpty());

        // 크기를 바꾸지 않은 리타깃 pose에서의 중심이다.
        ScaleScene plain(14000 + round);
        REQUIRE(plain.BindBones());
        const uint32 bone = plain.source.Find(pivot);
        expected.ScaleMesh(CenterOf(scale, plain.binding->Source().PoseComponent(bone).translation),
                           factor);
        REQUIRE(expected.BindBones());
        for (uint32 at = 0; at < plain.source.Count(); ++at) {
            CHECK(ik_test::NearPoint(expected.binding->Source().PoseComponent(at).translation,
                                     scaled.binding->Source().PoseComponent(at).translation,
                                     1.0e-3));
        }

        for (uint32 frame = 0; frame < 3; ++frame) {
            scaled.PoseSource();
            scaled.source.pose[0].translation += Vec3(ik_test::RandomVector(scaled.random, 100.0));
            Array<Transform3f> component = scaled.source.PoseComponent();
            RetargetInput input;
            input.source = component.View();
            // 중심의 본이 빠진 것과, 루트까지 빠진 것도 본다.
            Array<uint16> given(scaled.allocator);
            for (uint32 at = 0; at < scaled.source.Count(); ++at) {
                const bool isMissing =
                    frame > 0 &&
                    (at == bone || at == scaled.source.Find("hand_l") || (frame == 2 && at == 0));
                if (!isMissing) {
                    REQUIRE(given.TryPushBack(static_cast<uint16>(at)));
                    continue;
                }

                // 리타깃 pose의 모양으로 부모에 이은 자리다.
                const Transform3d rest = plain.binding->Source().PoseComponent(at);
                const int32 parent = plain.source.parents[at];
                component[at] =
                    (parent < 0
                         ? rest
                         : Transform3d::MultiplyDiscardShear(
                               rest.RelativeToDiscardShear(plain.binding->Source().PoseComponent(
                                   static_cast<uint32>(parent))),
                               component[static_cast<usize>(parent)].ToTransform3d()))
                        .RoundToTransform3f();
            }

            Array<Transform3f> grown(scaled.allocator);
            REQUIRE(grown.TryAppend(component.View()));
            const Vec3d center = CenterOf(scale, Vec3d(component[bone].translation));
            for (Transform3f& at : grown) {
                at.translation = Vec3(center + (Vec3d(at.translation) - center) * factor);
            }

            for (uint32 at = 0; at < scaled.source.Count(); ++at) {
                bool isGiven = false;
                for (const uint16 listed : given) {
                    isGiven = isGiven || listed == at;
                }

                if (!isGiven) {
                    component[at].translation = Vec3(NotANumber, 0, 0);
                }
            }

            input.sourceEvaluated = given.View();
            CHECK(static_cast<RetargetScene&>(scaled).Run(input).rejectedStep ==
                  RetargetResult::None);
            input.source = grown.View();
            input.sourceEvaluated = {};
            (void)static_cast<RetargetScene&>(expected).Run(input);
            CHECK(NearPose(expected.result.View(), scaled.result.View(), 5.0e-3, 2.0e-4));
        }
    }
}

// 쓸 수 없는 설정이면 크기를 바꾸지 않는다. 크기가 1이면 중심을 찾지 않는다.
TEST(RetargetSourceScale_ReportsWhatItCannotUse) {
    for (uint32 kind = 0; kind < 4; ++kind) {
        ScaleScene scene(1410);
        RetargetSourceScale& scale = scene.retarget->sourceScale;
        scale.scale = kind == 0 ? NotANumber : kind == 3 ? 1.0f : 2.0f;
        scale.pivot = kind == 0 ? RetargetScalePivot::Origin : RetargetScalePivot::Bone;
        scale.pivotBone = kind == 1 || kind == 3 ? scene.Intern("wing") : Name{};
        if (kind == 2) {
            scene.Rig(RetargetSide::Source).rootBone = {};
        }

        REQUIRE(scene.BindBones());
        CHECK(scene.binding->Issues().Size() == (kind == 3 ? 0u : 1u));
        CHECK(scene.CountIssues(Issue::InvalidSetting, "") == (kind == 0 ? 1u : 0u));
        CHECK(scene.CountIssues(Issue::MissingBone, "wing") == (kind == 1 ? 1u : 0u));
        CHECK(scene.CountIssues(Issue::MissingBone, "") == (kind == 2 ? 1u : 0u));
        if (kind < 3) {
            CHECK(scene.binding->Issues()[0].side == RetargetSide::Source);
            CHECK(scene.binding->Issues()[0].step == RetargetBindIssue::NoStep);
        }

        CHECK(scene.binding->Source().PoseScale().IsIdentity());
        ScaleScene plain(1410);
        REQUIRE(plain.BindBones());
        CHECK(plain.binding->Source().PoseLocal()[3].translation ==
              scene.binding->Source().PoseLocal()[3].translation);
    }
}

TEST(RetargetSourceScale_StaysInItsRange) {
    for (const float listed : {0.0f, -2.0f, 0.005f, 1.0e37f}) {
        ScaleScene scene(1411);
        scene.retarget->sourceScale.scale = listed;
        REQUIRE(scene.BindBones());
        CHECK(scene.binding->Issues().IsEmpty());
        CHECK(scene.binding->Source().PoseScale().factor ==
              (listed > 1.0f ? 10000.0 : static_cast<double>(0.01f)));
    }
}

} // namespace rocks::retarget_source_scale_tests_file
