#include "PlumePortRandom.h"
#include "SkeletalMeshPortFunctionShared.h"
#include "SkeletalMeshPortRowFunctions.h"

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

// SkeletalMesh 포트 뼈 함수다(Docs/Design/Plume/09-DataPorts/
// 09.21.6-Pu8g4SkeletalMeshFunctions.ko.md 뼈·소켓 — UE NDISkeletalMesh_BoneSampling.cpp
// VMGetSkinnedBoneData·VMRandomBone·VMGetFilteredBone 꼴).
namespace rocks::skeletal_mesh_port_vm {

namespace {

// 뼈·소켓 값 하나(handler로 바꾼 위치·회전·크기)다.
struct BoneValue {
    Vec3 position;
    Quat rotation;
    Vec3 scale;
};

BoneValue Transformed(const Handler& handler, const Transform3f& value, bool previous) noexcept {
    return BoneValue{handler.Position(value.translation, previous),
                     handler.Rotation(value.rotation, previous),
                     handler.Scale(value.scale, previous)};
}

// 출력: Position xyz, Rotation xyzw, Scale xyz, Velocity xyz(13 성분). interpolated면 입력 1이
// Interpolation이다. 번호 b ≥ B는 소켓 b − B다. 메시가 없거나 범위 밖이면 위치 = handler(0),
// 회전 = 단위, 크기 = 0이다(9.21.6절 — UE는 메시 없음 길에서 크기 칸을 쓰지 않음, 고침 PUD368 (g)).
// 속도는 Lerp하지 않은 지금·이전 위치로 센다(고침, PUD368 (j)).
ErrorCode BoneDataRows(const PlumeVmExternalContext& context, Space space,
                       bool interpolated) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    const float invDt = InvDeltaSeconds(state);
    const int32 bones = BoneTotal(state);
    const int32 sockets = SocketTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 index = context.InputInt(0, row);
        BoneValue now;
        BoneValue before;
        if (index >= 0 && index < bones) {
            now = Transformed(handler, ComponentBone(state, index, false), false);
            before = Transformed(handler, ComponentBone(state, index, true), true);
        } else if (index >= bones && index - bones < sockets) {
            now = Transformed(handler, ComponentSocket(state, index - bones, false), false);
            before = Transformed(handler, ComponentSocket(state, index - bones, true), true);
        } else {
            now = BoneValue{handler.Position(Vec3::Zero(), false), Quat::Identity(), Vec3::Zero()};
            before =
                BoneValue{handler.Position(Vec3::Zero(), true), Quat::Identity(), Vec3::Zero()};
        }

        const Vec3 velocity = (now.position - before.position) * invDt;
        BoneValue out = now;
        if (interpolated) {
            const float interp = context.InputFloat(1, row);
            out.position = Lerp(before.position, now.position, interp);
            out.rotation = Slerp(before.rotation, now.rotation, interp);
            out.scale = Lerp(before.scale, now.scale, interp);
        }

        SetVec3(context, 0, row, out.position);
        SetQuat(context, 3, row, out.rotation);
        SetVec3(context, 7, row, out.scale);
        SetVec3(context, 10, row, velocity);
    }

    return ErrorCode::None;
}

// 제외 뼈를 건너뛴 r번째 뼈다(9.21.6절 RandomBone·GetUnfilteredBone — r ≥ e면 r + 1, 고침
// PUD368 (d)(f)).
int32 SkipExcluded(const SkeletalMeshPortInstanceData& state, int32 r) noexcept {
    return state.excludedBone >= 0 && r >= state.excludedBone ? r + 1 : r;
}

// 필터 목록 차례 slot의 뼈 번호다.
int32 ListedBone(const SkeletalMeshPortInstanceData& state, int32 slot) noexcept {
    return static_cast<int32>(state.filteredAndUnfilteredBones[static_cast<usize>(slot)]);
}

// 제외 뼈를 뺀 뼈 수다(뽑을 뼈 — 메시가 없으면 0).
int32 SampledBoneTotal(const SkeletalMeshPortInstanceData& state) noexcept {
    const int32 bones = BoneTotal(state);
    return bones - (bones > 0 && state.excludedBone >= 0 ? 1 : 0);
}

} // namespace

ErrorCode GetSkinnedBoneDataRows(const PlumeVmExternalContext& context) noexcept {
    return BoneDataRows(context, Space::Local, false);
}

ErrorCode GetSkinnedBoneDataWSRows(const PlumeVmExternalContext& context) noexcept {
    return BoneDataRows(context, Space::World, false);
}

ErrorCode GetSkinnedBoneDataInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return BoneDataRows(context, Space::Local, true);
}

ErrorCode GetSkinnedBoneDataWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return BoneDataRows(context, Space::World, true);
}

ErrorCode IsValidBoneRows(const PlumeVmExternalContext& context) noexcept {
    const int32 bones = BoneTotal(StateOf(context));
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 bone = context.InputInt(0, row);
        SetBool(context, 0, row, bone >= 0 && bone < bones);
    }

    return ErrorCode::None;
}

// 뽑을 뼈가 없으면 −1(난수를 쓰지 않음), 아니면 제외 뼈를 건너뛴 균등 뼈다.
ErrorCode RandomBoneRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = SampledBoneTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 bone = -1;
        if (count > 0) {
            PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
            bone = SkipExcluded(state, random.RandRange(0, count - 1));
        }

        context.SetOutputInt(0, row, bone);
    }

    return ErrorCode::None;
}

ErrorCode GetBoneCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, BoneTotal(StateOf(context)));
}

ErrorCode GetParentBoneRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 bones = BoneTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 bone = context.InputInt(0, row);
        const int32 parent =
            bone >= 0 && bone < bones ? state.bones->ParentIndex(static_cast<uint32>(bone)) : -1;
        context.SetOutputInt(0, row, parent);
    }

    return ErrorCode::None;
}

ErrorCode RandomFilteredBoneRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = FilteredBoneTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 bone = -1;
        if (count > 0) {
            PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
            bone = ListedBone(state, random.RandRange(0, count - 1));
        }

        context.SetOutputInt(0, row, bone);
    }

    return ErrorCode::None;
}

ErrorCode GetFilteredBoneCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, FilteredBoneTotal(StateOf(context)));
}

ErrorCode GetFilteredBoneRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = FilteredBoneTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 bone =
            count > 0 ? ListedBone(state, ClampIndex(context.InputInt(0, row), count)) : -1;
        context.SetOutputInt(0, row, bone);
    }

    return ErrorCode::None;
}

// 필터 목록이 있으면 그 뒤쪽(나머지 무리), 없으면 제외 뼈를 건너뛴 균등 뼈다(PUD368 (d)).
ErrorCode RandomUnfilteredBoneRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = UnfilteredBoneTotal(state);
    const bool listed = !state.filteredAndUnfilteredBones.IsEmpty();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 bone = -1;
        if (count > 0) {
            PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
            const int32 r = random.RandRange(0, count - 1);
            bone = listed ? ListedBone(state, state.filteredBoneCount + r) : SkipExcluded(state, r);
        }

        context.SetOutputInt(0, row, bone);
    }

    return ErrorCode::None;
}

ErrorCode GetUnfilteredBoneCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, UnfilteredBoneTotal(StateOf(context)));
}

ErrorCode GetUnfilteredBoneRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 count = UnfilteredBoneTotal(state);
    const bool listed = !state.filteredAndUnfilteredBones.IsEmpty();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 bone = -1;
        if (count > 0) {
            const int32 r = ClampIndex(context.InputInt(0, row), count);
            bone = listed ? ListedBone(state, state.filteredBoneCount + r) : SkipExcluded(state, r);
        }

        context.SetOutputInt(0, row, bone);
    }

    return ErrorCode::None;
}

} // namespace rocks::skeletal_mesh_port_vm
