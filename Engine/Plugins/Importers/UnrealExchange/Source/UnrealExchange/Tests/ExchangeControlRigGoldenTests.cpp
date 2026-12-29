#include "ExchangeControlRigGoldenPoses.h"
#include "ExchangeControlRigGoldenProject.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigInstance.h>
#include <Core/Math/MathUtility.h>
#include <stdio.h>

// UE에서 만든 Control Rig의 golden 시험이다(Docs/Design/UnrealExchange 28.14절). 들인 rig를
// 컴파일해 UE와 같은 입력으로 돌리고 모든 본을 견준다.
using namespace rocks;
using namespace rocks::exchange_test;
using namespace rocks::exchange_control_rig_test;
namespace exchange_control_rig_golden_tests_file {

namespace {

using Poses = ExchangeControlRigGoldenPoses;

constexpr double FrameSeconds = 1.0 / 30.0;
constexpr usize FrameCount = 12;
constexpr usize RigCount = 5;
constexpr StringView AllCreated =
    "asset-import-unreal: 7 created, 0 reimported, 0 failed, 0 skipped";

// 두 자리, 두 회전, 두 크기의 허용 차이다.
struct Tolerance {
    double distance = 0.0;
    double degrees = 0.0;
    double scale = 0.0;

    void Widen(const Tolerance& other) noexcept {
        distance = math::Max(distance, other.distance);
        degrees = math::Max(degrees, other.degrees);
        scale = math::Max(scale, other.scale);
    }
};

// UE는 IK 노드의 여러 곳을 float으로 셈하고, 골든은 소수점 여섯 자리까지 적는다.
constexpr Tolerance Same = {0.001, 0.005, 0.00001};

// UE의 노드가 어림으로 셈하는 본이다. 이름은 앞부분이다.
struct Approximation {
    StringView bones;
    Tolerance allowed;
};

constexpr Approximation Approximations[] = {
    // 곡선을 64점으로만 재고, 그 사이의 관절은 거리의 비율로 놓는다.
    {"spine", {0.015, 0.1, 0.00001}},
    // 스프링의 지수 함수를 어림식으로 셈한다.
    {"weight", {0.005, 0.005, 0.00001}},
};

const Tolerance& AllowedFor(StringView bone) noexcept {
    for (const Approximation& each : Approximations) {
        if (bone.StartsWith(each.bones)) {
            return each.allowed;
        }
    }

    return Same;
}

Tolerance Difference(const Transform3d& expected, const Transform3d& made) noexcept {
    const Vec3d scale = made.scale - expected.scale;
    return {(made.translation - expected.translation).Length(),
            math::RadiansToDegrees(AngularDistance(made.rotation, expected.rotation)),
            scale.Length()};
}

// 들인 rig 하나를 UE가 준 입력으로 돌린다.
struct Player {
    Player(Allocator& allocator, NamePool& pool) noexcept : names(pool), instance(allocator) {
    }

    uint32 Find(RigElementKind kind, StringView name) noexcept {
        const auto key = names.TryIntern(name);
        return key ? instance.Hierarchy().Find(RigElementKey{kind, key.Value()})
                   : RigHierarchy::NoElement;
    }

    usize BoneCount() const noexcept {
        usize count = 0;
        const RigHierarchy& hierarchy = instance.Hierarchy();
        for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
            count += hierarchy.Key(element).kind == RigElementKind::Bone ? 1 : 0;
        }

        return count;
    }

    bool Give(const Poses::Input& input) noexcept {
        const bool isBone = input.kind == Poses::InputKind::Bone;
        const uint32 element =
            Find(isBone ? RigElementKind::Bone : RigElementKind::Control, input.name.View());
        if (element == RigHierarchy::NoElement) {
            return false;
        }

        RigHierarchy& hierarchy = instance.Hierarchy();
        switch (input.kind) {
        case Poses::InputKind::Bone:
        case Poses::InputKind::Transform:
            return hierarchy.SetTransform(element, input.value, RigSpace::Local);
        case Poses::InputKind::Float:
            return hierarchy.SetControlValue(element, RigControlValue::FromFloat(input.number));
        case Poses::InputKind::Position:
            return hierarchy.SetControlValue(element,
                                             RigControlValue::FromVec3(input.value.translation));
        }

        return false;
    }

    // 본마다 견주고 가장 큰 차이를 worst에 모은다. 허용보다 다른 본은 보인다.
    bool Matches(StringView rig, usize frame, const Poses::Frame& expected,
                 Tolerance& worst) noexcept {
        // 이름이 겹치지 않으므로 수가 같으면 모든 본이 있다.
        bool isSame = expected.bones.Size() == BoneCount();
        for (const Poses::Bone& bone : expected.bones) {
            const StringView name = bone.name.View();
            const uint32 element = Find(RigElementKind::Bone, name);
            if (element == RigHierarchy::NoElement) {
                printf("  %.*s has no bone %.*s\n", static_cast<int>(rig.ByteCount()), rig.Data(),
                       static_cast<int>(name.ByteCount()), name.Data());
                return false;
            }

            const Tolerance found =
                Difference(bone.value, instance.Hierarchy().Transform(element, RigSpace::Global));
            worst.Widen(found);
            const Tolerance& allowed = AllowedFor(name);
            // NaN은 같지 않다.
            if (!(found.distance <= allowed.distance && found.degrees <= allowed.degrees &&
                  found.scale <= allowed.scale)) {
                printf("  %.*s frame %zu %.*s: %.6f cm, %.6f degrees, scale %.6f\n",
                       static_cast<int>(rig.ByteCount()), rig.Data(), frame,
                       static_cast<int>(name.ByteCount()), name.Data(), found.distance,
                       found.degrees, found.scale);
                isSame = false;
            }
        }

        return isSame;
    }

    NamePool& names;
    ControlRigInstance instance;
};

// 묶음을 scene의 프로젝트에 들인다. 옮기지 못한 것이 하나라도 있으면 거짓이다.
bool ImportBundle(Scene& scene, Tool& tool) noexcept {
    scene.bundle.Clear();
    if (!FixtureSourcePath(ExchangeControlRigGoldenProject::Bundle, scene.bundle)) {
        return false;
    }

    const StringView run[] = {scene.bundle.View(), scene.project.View()};
    const bool isImported =
        tool.Unreal(run) == 0 && tool.Out(AllCreated) && !tool.Error("CR_Golden");
    if (!isImported) {
        tool.Print("asset-import-unreal");
    }

    return isImported;
}

} // namespace

// IK, 스플라인, 조준과 제약, 스프링, 다른 rig의 함수, 반복, 조립한 rig가 UE와 같은 자세를 낸다.
TEST(UnrealExchangeControlRigGolden_MatchesUnreal) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ctr13-golden");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        REQUIRE(ImportBundle(scene, tool));
        Poses golden(allocator);
        REQUIRE(golden.Read(allocator));
        CHECK(golden.rigs.Size() == RigCount);
        ExchangeControlRigGoldenProject project(allocator, scene, tool);
        REQUIRE(project.Open());
        REQUIRE(project.Compile("CR_GoldenLimb"));
        for (const Poses::Rig& rig : golden.rigs) {
            const StringView name = rig.name.View();
            const auto data = project.Load(name);
            REQUIRE(data);
            Player player(allocator, project.Names());
            REQUIRE(player.instance.Bind(data, SharedPtr<const ControlRigBones>()));
            RigExecuteInput input;
            input.deltaSeconds = FrameSeconds;
            REQUIRE(player.instance.ConstructIfRequested(input));
            CHECK(rig.frames.Size() == FrameCount);
            Tolerance worst;
            for (usize frame = 0; frame < rig.frames.Size(); ++frame) {
                for (const Poses::Input& each : rig.frames[frame].inputs) {
                    CHECK(player.Give(each));
                }

                input.worldSeconds = static_cast<double>(frame) * FrameSeconds;
                const RigExecuteResult ran = player.instance.Execute(RigEvent::Forward, input);
                CHECK(ran.isComplete && ran.failureCount == 0);
                CHECK(player.Matches(name, frame, rig.frames[frame], worst));
            }

            printf("  %.*s: at most %.7f cm, %.7f degrees, scale %.7f\n",
                   static_cast<int>(name.ByteCount()), name.Data(), worst.distance, worst.degrees,
                   worst.scale);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_control_rig_golden_tests_file
