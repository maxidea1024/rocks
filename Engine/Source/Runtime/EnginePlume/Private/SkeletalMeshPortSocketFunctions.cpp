#include "PlumePortRandom.h"
#include "SkeletalMeshPortFunctionShared.h"
#include "SkeletalMeshPortRowFunctions.h"

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

// SkeletalMesh 포트 소켓·bounds 함수다(Docs/Design/Plume/09-DataPorts/
// 09.21.6-Pu8g4SkeletalMeshFunctions.ko.md 뼈·소켓·bounds — UE NDISkeletalMesh_BoneSampling.cpp
// VMGetFilteredSocket…·VMGetPreSkinnedLocalBounds 꼴). 소켓 수는 인스턴스 필터 소켓 목록 길이다
// (메시가 없으면 0 — UE는 포트 칸 길이를 쓰는 함수가 있음, 고침 PUD368 (ab)).
namespace rocks::skeletal_mesh_port_vm {

namespace {

// 필터 뼈 수 + 소켓 수다(…OrBone 함수).
int32 SocketOrBoneTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    return FilteredBoneTotal(state) + SocketTotal(state);
}

// 필터 뼈 목록 차례 r(< 필터 뼈 수) 또는 소켓 r − 필터 뼈 수의 뼈 번호(B + 소켓)다.
int32 SocketOrBoneAt(const SkeletalMeshPortInstanceData& state, int32 r) noexcept {
    const int32 filtered = FilteredBoneTotal(state);
    if (r < filtered) {
        return static_cast<int32>(state.filteredAndUnfilteredBones[static_cast<usize>(r)]);
    }

    return state.filteredSocketBoneOffset + (r - filtered);
}

} // namespace

ErrorCode RandomFilteredSocketRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = SocketTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 bone = -1;
        if (count > 0) {
            PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
            bone = state.filteredSocketBoneOffset + random.RandRange(0, count - 1);
        }

        context.SetOutputInt(0, row, bone);
    }

    return ErrorCode::None;
}

ErrorCode GetFilteredSocketCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, SocketTotal(StateOf(context)));
}

// 입력: Socket Index, Apply World Transform. 출력: Translation xyz, Rotation xyzw, Scale xyz.
// 지금 소켓 값이다(소켓이 없으면 0·단위·0 — UE 그대로).
ErrorCode GetFilteredSocketTransformRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = SocketTotal(state);
    const Handler world{&state, Space::World};
    const Handler local{&state, Space::Local};
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Vec3 position = Vec3::Zero();
        Quat rotation = Quat::Identity();
        Vec3 scale = Vec3::Zero();
        if (count > 0) {
            const int32 socket = ClampIndex(context.InputInt(0, row), count);
            const Transform3f value = ComponentSocket(state, socket, false);
            const Handler& handler = context.InputInt(1, row) != VmFalse ? world : local;
            position = handler.Position(value.translation);
            rotation = handler.Rotation(value.rotation);
            scale = handler.Scale(value.scale);
        }

        SetVec3(context, 0, row, position);
        SetQuat(context, 3, row, rotation);
        SetVec3(context, 7, row, scale);
    }

    return ErrorCode::None;
}

ErrorCode GetFilteredSocketRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = SocketTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 bone =
            count > 0 ? state.filteredSocketBoneOffset + ClampIndex(context.InputInt(0, row), count)
                      : -1;
        context.SetOutputInt(0, row, bone);
    }

    return ErrorCode::None;
}

ErrorCode RandomFilteredSocketOrBoneRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = SocketOrBoneTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 bone = -1;
        if (count > 0) {
            PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
            bone = SocketOrBoneAt(state, random.RandRange(0, count - 1));
        }

        context.SetOutputInt(0, row, bone);
    }

    return ErrorCode::None;
}

ErrorCode GetFilteredSocketOrBoneCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, SocketOrBoneTotal(StateOf(context)));
}

// 위쪽은 자르지 않는다(소켓 수를 넘은 번호는 뼈 함수에서 범위 밖 값 — UE 그대로, 9.21.6절).
ErrorCode GetFilteredSocketOrBoneRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = SocketOrBoneTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 index = context.InputInt(0, row);
        const int32 bone = count > 0 && index >= 0 ? SocketOrBoneAt(state, index) : -1;
        context.SetOutputInt(0, row, bone);
    }

    return ErrorCode::None;
}

// 출력: Center, ExtentsMin, ExtentsMax, Extents, Half Extents(UE VMGetPreSkinnedLocalBounds 3977 —
// Min·Max = Center ∓ Half). 메시가 없으면 모두 0이다.
ErrorCode GetPreSkinnedLocalBoundsRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool has = HasMesh(state);
    const Vec3 center = has ? state.boundsCenter : Vec3::Zero();
    const Vec3 extents = has ? state.boundsExtents : Vec3::Zero();
    const Vec3 half = extents * 0.5f;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetVec3(context, 0, row, center);
        SetVec3(context, 3, row, center - half);
        SetVec3(context, 6, row, center + half);
        SetVec3(context, 9, row, extents);
        SetVec3(context, 12, row, half);
    }

    return ErrorCode::None;
}

} // namespace rocks::skeletal_mesh_port_vm
