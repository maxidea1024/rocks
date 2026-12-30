#pragma once

#include "../Private/PlumeSkinningData.h"
#include "../Private/SkeletalMeshPortInstanceData.h"
#include "../Private/SkeletalMeshPortMeshFill.h"
#include "../Private/SkeletalMeshPortNames.h"
#include "../Private/SkeletalMeshPortRuntime.h"
#include "../Private/SkeletalMeshPortSettings.h"
#include "../Private/SkeletalMeshPortTransforms.h"
#include "EnginePlumePortVmRun.h"

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// SkeletalMesh 포트 뼈·소켓 함수 시험의 장면이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "함수 golden"). 스켈레톤 하나(뼈 다섯 — root →
// spine → arm_l·arm_r, root → leg, 가상 뼈 "VB spine_leg", 소켓 grip(arm_l)·hat(root))로 뼈 목록을
// 만들고, 인스턴스 칸은 초기화와 같은 채우기 함수(SkeletalMeshPortFillBones·FillSockets)로
// 채운다. 변환은 SkeletalMeshPortApplyTransforms로 둔다. 컴포넌트 뼈 값(공유 skinning)은 시험이
// 직접 쓴다(이전·지금이 다르게).
namespace rocks::engine_plume_skeletal_mesh_test {

using namespace rocks::engine_plume_port_vm_test;

inline constexpr float SceneDeltaSeconds = 0.5f;
inline constexpr int32 BoneRoot = 0;
inline constexpr int32 BoneSpine = 1;
inline constexpr int32 BoneArmL = 2;
inline constexpr int32 BoneArmR = 3;
inline constexpr int32 BoneLeg = 4;
// 가상 뼈는 메시 뼈 뒤에 붙는다(PoseSkeleton 본 번호).
inline constexpr int32 BoneVirtual = 5;
inline constexpr int32 SceneBoneCount = 6;
inline constexpr StringView VirtualBoneName = "VB spine_leg";
inline constexpr double HalfPi = 1.5707963267948966;

// 기준 local 값이다(뼈 차례). spine은 Z 90° 회전, arm_l은 크기 (1, 2, 1)이다.
struct SceneBoneDesc {
    StringView name;
    int32 parent;
    double translation[3];
    bool turn;
    double scale[3];
};

inline constexpr SceneBoneDesc SceneBones[] = {
    {"root", -1, {0.0, 0.0, 0.0}, false, {1.0, 1.0, 1.0}},
    {"spine", 0, {0.0, 0.0, 10.0}, true, {1.0, 1.0, 1.0}},
    {"arm_l", 1, {5.0, 0.0, 0.0}, false, {1.0, 2.0, 1.0}},
    {"arm_r", 1, {-5.0, 0.0, 0.0}, false, {1.0, 1.0, 1.0}},
    {"leg", 0, {0.0, 0.0, -10.0}, false, {1.0, 1.0, 1.0}},
};

inline Allocator& SceneAllocator() noexcept {
    return PortVmAllocator();
}

inline Quatd SceneTurn() noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), HalfPi);
}

// 스켈레톤과 그 뼈 목록이다(이름은 names 이름표).
struct SkeletalMeshScene {
    SkeletalMeshScene() noexcept : names(SceneAllocator()), skeleton(SceneAllocator()) {
        ready = names.Initialize().IsOk();
        for (const SceneBoneDesc& bone : SceneBones) {
            ready = ready && AddBone(bone);
        }

        VirtualBone virtualBone;
        virtualBone.sourceBone = Intern("spine");
        virtualBone.targetBone = Intern("leg");
        virtualBone.name = Intern(VirtualBoneName);
        ready = ready && skeleton.virtualBones.TryPushBack(virtualBone).IsOk();
        // grip: arm_l 기준 (1, 0, 0)·Z 90°·크기 (2, 1, 1). hat: root 기준 (0, 0, 20).
        BoneSocket grip;
        grip.name = Intern("grip");
        grip.boneName = Intern("arm_l");
        grip.relativeLocation = Vec3d(1.0, 0.0, 0.0);
        grip.relativeRotation = Rotator<double>(0.0, 90.0, 0.0);
        grip.relativeScale = Vec3d(2.0, 1.0, 1.0);
        BoneSocket hat;
        hat.name = Intern("hat");
        hat.boneName = Intern("root");
        hat.relativeLocation = Vec3d(0.0, 0.0, 20.0);
        ready = ready && skeleton.sockets.TryPushBack(grip).IsOk() &&
                skeleton.sockets.TryPushBack(hat).IsOk();
        if (!ready) {
            return;
        }

        auto made = SharedPtr<PoseSkeleton>::TryMake(SceneAllocator(), SceneAllocator());
        PoseSkeletonReport report(SceneAllocator());
        ready = made && BuildPoseSkeleton(skeleton, *made.Value(), report).IsOk() &&
                made.Value()->BoneCount() == static_cast<uint32>(SceneBoneCount);
        if (ready) {
            bones = SharedPtr<const PoseSkeleton>(Move(made.Value()));
        }
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBone(const SceneBoneDesc& desc) noexcept {
        BoneInfo bone(SceneAllocator());
        bone.name = Intern(desc.name);
        bone.parentIndex = desc.parent;
        const Transform local(desc.turn ? SceneTurn() : Quatd::Identity(),
                              Vec3d(desc.translation[0], desc.translation[1], desc.translation[2]),
                              Vec3d(desc.scale[0], desc.scale[1], desc.scale[2]));
        return skeleton.bones.bones.TryPushBack(Move(bone)).IsOk() &&
               skeleton.bones.referencePose.TryPushBack(local).IsOk() &&
               skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    NamePool names;
    Skeleton skeleton;
    SharedPtr<const PoseSkeleton> bones;
    bool ready = false;
};

// 포트 칸(필터 뼈·소켓·제외 뼈)이다.
struct SceneFilters {
    Span<const StringView> bones;
    Span<const StringView> sockets;
    StringView excludeBone;
    // 참이면 컴포넌트가 있는 길(소켓은 뼈 상대 값)이다.
    bool component = false;
};

// 인스턴스 칸이다(메시 검사를 통과한 것처럼 — bounds는 손으로 둔다).
struct SkeletalMeshSceneState {
    SkeletalMeshSceneState(SkeletalMeshScene& scene, const SceneFilters& filters = {}) noexcept
        : state(SceneAllocator()),
          runtime(SceneAllocator(), SkeletalMeshPortSettings(SceneAllocator())) {
        SkeletalMeshPortSettings settings(SceneAllocator());
        ready = scene.ready && Texts(filters.bones, settings.filteredBones) &&
                Texts(filters.sockets, settings.filteredSockets) &&
                settings.excludeBoneName.TryAssign(filters.excludeBone).IsOk();
        if (!ready) {
            return;
        }

        state.bones = scene.bones;
        state.meshValid = true;
        state.componentValid = filters.component;
        state.boundsCenter = Vec3(1.0f, 2.0f, 3.0f);
        state.boundsExtents = Vec3(10.0f, 20.0f, 40.0f);
        state.frameDeltaSeconds = SceneDeltaSeconds;
        ready = SkeletalMeshPortFillBones(state, settings, &scene.names, "SkeletalMeshScene",
                                          SceneAllocator())
                    .IsOk() &&
                SkeletalMeshPortFillSockets(state, settings, &scene.names, "SkeletalMeshScene",
                                            SceneAllocator())
                    .IsOk();
    }

    static bool Texts(Span<const StringView> from, Array<String>& out) noexcept {
        for (const StringView text : from) {
            String value(SceneAllocator());
            if (!value.TryAssign(text) || !out.TryPushBack(Move(value))) {
                return false;
            }
        }

        return true;
    }

    // 이전 변환 previous로 한 번 채우고 옮긴 뒤 지금 변환 current로 채운다(앞 tick과 같은 차례).
    void SetTransforms(const Transform& previous, const Transform& current) noexcept {
        state.componentWorldTransform = previous;
        SkeletalMeshPortApplyTransforms(state);
        SkeletalMeshPortKeepPrevious(state);
        state.componentWorldTransform = current;
        SkeletalMeshPortApplyTransforms(state);
    }

    // 공유 skinning 항목(지금 = 1쪽)을 손으로 만들어 쥔다(SkinOnTheFly 결합).
    bool UseSkinning(Span<const Transform3f> previous, Span<const Transform3f> current) noexcept {
        auto made = SharedPtr<PlumeSkinningData>::TryMake(SceneAllocator(), SceneAllocator());
        if (!made || !made.Value()->componentSpace[0].TryAppend(previous) ||
            !made.Value()->componentSpace[1].TryAppend(current)) {
            return false;
        }

        made.Value()->current = 1;
        made.Value()->valid = true;
        state.skinning = Move(made.Value());
        state.skinningMode = PlumeSkeletalMeshSkinningMode::SkinOnTheFly;
        return true;
    }

    PortVmResult Run(StringView function, Span<const uint32> inputs, int32 rows = 1) noexcept {
        return RunPortVm(skeletal_mesh_port::Type, skeletal_mesh_port::FunctionVersion, runtime,
                         &state, function, inputs, rows);
    }

    SkeletalMeshPortInstanceData state;
    SkeletalMeshPortRuntime runtime;
    bool ready = false;
};

} // namespace rocks::engine_plume_skeletal_mesh_test
