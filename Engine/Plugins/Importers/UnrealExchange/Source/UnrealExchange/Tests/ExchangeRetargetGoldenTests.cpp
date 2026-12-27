#include "ExchangeRetargetGoldenPoses.h"
#include "ExchangeRetargetGoldenProject.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <PoseRetarget/RetargetResult.h>
#include <PoseRetarget/RetargetRunInfo.h>
#include <PoseRetarget/RetargetRunner.h>
#include <stdio.h>

// UE에서 만든 rig 둘과 리타기터의 golden 시험이다(Docs/Design/UnrealExchange 26.7절).
using namespace rocks;
using namespace rocks::exchange_test;
using namespace rocks::exchange_retarget_test;
namespace exchange_retarget_golden_tests_file {

namespace {

constexpr float FrameSeconds = 1.0f / 30.0f;
// 오버라이드 묶음을 켠 run에 게임이 주는 값이다(RocksExportGoldenRetargetPoses.cpp의 MakeChoice).
constexpr float ArmCurve = 0.8f;
constexpr double Armor = 0.6;

// 두 자리와 두 회전의 허용 차이다.
struct Tolerance {
    double distance;
    double degrees;
};

// 골든은 소수점 다섯 자리까지 적고 Rocks는 local pose를 float으로 돌려준다.
constexpr Tolerance Same = {0.005, 0.01};

// Rocks가 일부러 UE와 다르게 푸는 run이다. bone과 그 자손만 tolerance까지 다를 수 있고, 그
// 가운데 적어도 하나는 least보다 더 달라야 한다. 차이가 사라졌으면 이 표를 고친다.
struct KnownDifference {
    StringView run;
    StringView bone;
    Tolerance tolerance;
    Tolerance least;
};

constexpr KnownDifference KnownDifferences[] = {
    // UE는 원본에서 Y축, 대상에서 X축을 골라 다리를 90도쯤 더 돌린다(PoseRetarget 1.5절).
    {"Pole", "thigh_l", {12.0, 79.0}, {11.0, 75.0}},
    // UE는 비틀기로 본의 회전만 돌리고 자리는 두지 않는다(IkRig 1.5절). Twistless가 뺀 것이다.
    {"Solver0", "upperarm_l", {1.0, 14.0}, {0.5, 10.0}},
    // UE는 하나만 잠근 축을 막지 않는다(IkRig 1.5절). Unlocked가 푼 것이다.
    {"Solver5", "pelvis", {0.15, 0.5}, {0.02, 0.1}},
};

// expected와 자리, 회전의 차이다.
Tolerance Difference(const Transform3d& expected, const Vec3d& position,
                     const Quatd& rotation) noexcept {
    return {(position - expected.translation).Length(),
            math::RadiansToDegrees(AngularDistance(rotation, expected.rotation))};
}

// 차이가 허용 안이면 참이다. 아니면 까닭을 보인다.
bool IsWithin(const Tolerance& difference, const Tolerance& tolerance, StringView run,
              const char* what, usize index) noexcept {
    const bool isWithin =
        difference.distance <= tolerance.distance && difference.degrees <= tolerance.degrees;
    if (!isWithin) {
        printf("  %.*s %s %zu: %.5f cm, %.5f degrees\n", static_cast<int>(run.ByteCount()),
               run.Data(), what, index, difference.distance, difference.degrees);
    }

    return isWithin;
}

// bone이 root이거나 그 자손이면 참이다.
bool IsUnder(const PoseSkeleton& bones, int32 bone, uint32 root) noexcept {
    while (bone >= 0 && static_cast<uint32>(bone) != root) {
        bone = bones.ParentIndex(static_cast<uint32>(bone));
    }

    return bone >= 0;
}

const KnownDifference* FindKnown(StringView run) noexcept {
    for (const KnownDifference& difference : KnownDifferences) {
        if (difference.run == run) {
            return &difference;
        }
    }

    return nullptr;
}

// 이름이 name인 본이다. 없으면 본의 수다.
uint32 FindBone(ExchangeRetargetGoldenProject& project, StringView name) noexcept {
    const PoseSkeleton& bones = project.Bones(RetargetSide::Target);
    const auto key = project.Names().TryIntern(name);
    uint32 bone = 0;
    while (bone < bones.BoneCount() && (!key || bones.BoneName(bone) != key.Value())) {
        ++bone;
    }

    return bone;
}

// out에는 일부러 다르게 둔 본의 가장 큰 차이를 모은다.
bool HasSamePose(ExchangeRetargetGoldenProject& project, StringView run,
                 Span<const Transform3d> expected, const IkPose& actual, Tolerance& out) noexcept {
    const PoseSkeleton& bones = project.Bones(RetargetSide::Target);
    const KnownDifference* known = FindKnown(run);
    const uint32 root = known == nullptr ? bones.BoneCount() : FindBone(project, known->bone);
    bool isSame =
        expected.Size() == bones.BoneCount() && (known == nullptr || root != bones.BoneCount());
    for (uint32 bone = 0; isSame && bone < expected.Size(); ++bone) {
        const Transform3d& made = actual.Component(bone);
        const Tolerance found = Difference(expected[bone], made.translation, made.rotation);
        const bool isKnown = known != nullptr && IsUnder(bones, static_cast<int32>(bone), root);
        if (isKnown) {
            out.distance = math::Max(out.distance, found.distance);
            out.degrees = math::Max(out.degrees, found.degrees);
        }

        isSame = IsWithin(found, isKnown ? known->tolerance : Same, run, "bone", bone);
    }

    return isSame;
}

// UE의 목표는 rig에 적은 차례다. rig의 목표마다 정한 자리가 하나씩 있어야 한다.
bool HasSameGoals(ExchangeRetargetGoldenProject& project, StringView run,
                  Span<const Transform3d> expected, const RetargetRunInfo& info) noexcept {
    const Array<IkRigGoal>& goals = project.Rig(RetargetSide::Target).goals;
    bool isSame = expected.Size() == goals.Size();
    for (usize index = 0; isSame && index < goals.Size(); ++index) {
        usize count = 0;
        for (const RetargetRunInfo::Goal& goal : info.goals) {
            if (goal.name == goals[index].name) {
                ++count;
                isSame =
                    isSame && IsWithin(Difference(expected[index], goal.position, goal.rotation),
                                       Same, run, "goal", index);
            }
        }

        if (count != 1) {
            printf("  %.*s goal %zu: %zu entries\n", static_cast<int>(run.ByteCount()), run.Data(),
                   index, count);
            isSame = false;
        }
    }

    return isSame;
}

} // namespace

// op을 하나씩 더하거나 프로필을 켜 가며 UE와 같은 움직임을 옮긴다.
TEST(UnrealExchangeRetargetGolden_MatchesUnreal) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "rtg9-golden-poses");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        REQUIRE(ExchangeRetargetGoldenProject::Import(scene, tool));
        ExchangeRetargetGoldenPoses golden(allocator);
        REQUIRE(golden.Read(allocator));
        ExchangeRetargetGoldenProject project(allocator, scene, tool);
        REQUIRE(project.Open());
        const RetargetSourceScale scale = project.Retarget().sourceScale;
        Array<Transform3f> source(allocator);
        Array<Transform3f> local(allocator);
        REQUIRE(source.TryResize(project.Bones(RetargetSide::Source).BoneCount()));
        REQUIRE(local.TryResize(project.Bones(RetargetSide::Target).BoneCount()));
        const auto curve = project.Names().TryIntern("ArmCurve");
        const auto value = project.Names().TryIntern("Armor");
        REQUIRE(curve && value);
        const RetargetCurve curves[] = {{curve.Value(), ArmCurve}};
        const RetargetGameValue values[] = {RetargetGameValue::Number(value.Value(), Armor)};
        usize knownCount = 0;
        for (const ExchangeRetargetGoldenPoses::Run& run : golden.runs) {
            const StringView name = run.name.View();
            REQUIRE(project.Enable(run));
            project.SetSourceScale(run.Has("SourceScale") ? scale : RetargetSourceScale{});
            const auto profile = project.Names().TryIntern(run.profile.View());
            REQUIRE(profile);
            RetargetBuildOptions options;
            options.usesDefaultProfiles = false;
            if (!run.profile.IsEmpty()) {
                options.profiles = Span<const Name>(&profile.Value(), 1);
            }

            const auto binding = project.Bind(options);
            REQUIRE(binding);
            RetargetRunner runner(allocator);
            REQUIRE(runner.Bind(binding));
            usize next = 0;
            Tolerance different = {};
            for (const ExchangeRetargetGoldenPoses::Pose& pose : golden.source) {
                REQUIRE(pose.bones.Size() == source.Size());
                for (usize bone = 0; bone < source.Size(); ++bone) {
                    source[bone] = pose.bones[bone].RoundToTransform3f();
                }

                RetargetInput input;
                input.source = source.View();
                input.deltaSeconds = FrameSeconds;
                input.curves = curves;
                input.gameValues = values;
                const RetargetResult result = runner.Run(input, local.View());
                CHECK(result.rejectedStep == RetargetResult::None &&
                      result.invalidSourceBone == RetargetResult::None && !result.hasInvalidTime);
                if (next == run.poses.Size() || run.poses[next].frame != pose.frame) {
                    continue;
                }

                REQUIRE(run.poses[next].bones.Size() == local.Size());
                CHECK(HasSamePose(project, name, run.poses[next].bones.View(), runner.TargetPose(),
                                  different));
                if (!run.goals.IsEmpty()) {
                    RetargetRunInfo info(allocator);
                    REQUIRE(runner.Describe(info));
                    CHECK(HasSameGoals(project, name, run.goals[next].bones.View(), info));
                }

                ++next;
            }

            CHECK(next == run.poses.Size());
            const KnownDifference* known = FindKnown(name);
            if (known != nullptr) {
                ++knownCount;
                CHECK(different.distance >= known->least.distance &&
                      different.degrees >= known->least.degrees);
            }
        }

        CHECK(knownCount == sizeof(KnownDifferences) / sizeof(KnownDifferences[0]));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_retarget_golden_tests_file
