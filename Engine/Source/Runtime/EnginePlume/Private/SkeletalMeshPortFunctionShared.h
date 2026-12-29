#pragma once

#include "PlumePortVmShared.h"
#include "SkeletalMeshPortInstanceData.h"

#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <PlumeVm/PlumeVmExternal.h>

// SkeletalMesh 포트 VM 함수가 같이 쓰는 읽기 도구다(Docs/Design/Plume/09-DataPorts/
// 09.21.6-Pu8g4SkeletalMeshFunctions.ko.md 공통·뼈·소켓 — UE FSkinnedPositionAccessorHelper·
// FNDITransformHandler).
namespace rocks::skeletal_mesh_port_vm {

using plume_port_vm::ClampIndex;
using plume_port_vm::CountRows;
using plume_port_vm::SetBool;
using plume_port_vm::SetQuat;
using plume_port_vm::SetVec3;
using plume_port_vm::Space;
using plume_port_vm::VmFalse;
using plume_port_vm::VmTrue;

using Handler = plume_port_vm::TransformHandler<SkeletalMeshPortInstanceData>;

inline const SkeletalMeshPortInstanceData& StateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const SkeletalMeshPortInstanceData*>(context.UserData());
}

// 9.21.6절 "dt 역수": World 프레임 dt의 역수(0이면 0)다.
inline float InvDeltaSeconds(const SkeletalMeshPortInstanceData& state) noexcept {
    return state.frameDeltaSeconds > 0.0f ? 1.0f / state.frameDeltaSeconds : 0.0f;
}

// 메시 검사를 통과해 뼈 목록이 있다(UE AreBonesAccessible — 9.21.6절 공통 "정점 창 없음").
inline bool HasMesh(const SkeletalMeshPortInstanceData& state) noexcept {
    return state.meshValid && static_cast<bool>(state.bones);
}

// 뼈 수 B다(메시가 없으면 0).
inline int32 BoneTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasMesh(state) ? static_cast<int32>(state.bones->BoneCount()) : 0;
}

// 필터 소켓 수다(메시가 없으면 0 — 9.21.6절 소켓 함수 "소켓 수").
inline int32 SocketTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasMesh(state) ? static_cast<int32>(state.filteredSockets.Size()) : 0;
}

inline int32 FilteredBoneTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasMesh(state) ? state.filteredBoneCount : 0;
}

inline int32 UnfilteredBoneTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return HasMesh(state) ? state.unfilteredBoneCount : 0;
}

// 뼈 bone(0 ≤ bone < B)의 component 공간 값이다(9.21.6절 공통 "skinning 모드"): 공유 skinning이
// 있으면 그 지금(previous 거짓)·이전 값, 없으면(`None`·컴포넌트 없음·등록 실패) 기준 pose(이전 =
// 지금). 공유 값 길이는 등록이 B로 맞춰 둔다(9.21.5절).
inline const Transform3f& ComponentBone(const SkeletalMeshPortInstanceData& state, int32 bone,
                                        bool previous) noexcept {
    const usize index = static_cast<usize>(bone);
    if (state.skinning) {
        const PlumeSkinningData& data = *state.skinning;
        return data.componentSpace[previous ? data.Previous() : data.Current()][index];
    }

    return state.bones->ReferenceComponent()[index];
}

// 필터 소켓 socket(0 ≤ socket < 소켓 수)의 component 공간 값이다(9.21.6절 "소켓 값" — local ×
// 뼈 값, 뼈 −1이면 local 그대로).
inline Transform3f ComponentSocket(const SkeletalMeshPortInstanceData& state, int32 socket,
                                   bool previous) noexcept {
    const SkeletalMeshPortSocket& entry = state.filteredSockets[static_cast<usize>(socket)];
    if (entry.bone < 0) {
        return entry.local;
    }

    return Transform3f::MultiplyDiscardShear(entry.local,
                                             ComponentBone(state, entry.bone, previous));
}

} // namespace rocks::skeletal_mesh_port_vm
