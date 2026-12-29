#include "PlumePortRandom.h"
#include "StaticMeshPortFunctionShared.h"
#include "StaticMeshPortRowFunctions.h"

// StaticMesh 포트 소켓 함수다(Docs/Design/Plume/09-DataPorts/09.20.7-Pu8g3StaticMeshFunctions.ko.md
// 소켓 — UE VMGetSocketCount·VMRandomSocket·VMGetSocketTransform 꼴).
namespace rocks::static_mesh_port_vm {

namespace {

// 소켓 목록의 고르기다: 모든 소켓(번호 그대로), 걸러진 무리, 나머지 무리.
enum class SocketList : uint8 {
    All,
    Filtered,
    Unfiltered,
};

int32 SocketTotal(const StaticMeshPortInstanceData& state) noexcept {
    return static_cast<int32>(state.sockets.Size());
}

int32 ListLength(const StaticMeshPortInstanceData& state) noexcept {
    return static_cast<int32>(state.filteredAndUnfilteredSockets.Size());
}

// 무리 안 차례 index의 소켓 번호다(무리가 비면 −1).
int32 SocketAt(const StaticMeshPortInstanceData& state, SocketList list, int32 index) noexcept {
    const int32 filtered = state.filteredSocketCount;
    switch (list) {
    case SocketList::All: {
        const int32 total = SocketTotal(state);
        return total > 0 ? ClampIndex(index, total) : -1;
    }
    case SocketList::Filtered:
        return filtered > 0
                   ? static_cast<int32>(state.filteredAndUnfilteredSockets[static_cast<usize>(
                         ClampIndex(index, filtered))])
                   : -1;
    case SocketList::Unfiltered: {
        const int32 count = ListLength(state) - filtered;
        return count > 0 ? static_cast<int32>(state.filteredAndUnfilteredSockets[static_cast<usize>(
                               ClampIndex(index, count) + filtered)])
                         : -1;
    }
    }

    return -1;
}

struct SocketValue {
    Vec3 position;
    Quat rotation;
    Vec3 scale;
};

// 소켓(없으면 −1 — 원점·단위 회전·크기 1)의 지금(previous 거짓)·이전 값이다.
SocketValue SocketTransform(const StaticMeshPortInstanceData& state, const Handler& handler,
                            int32 socket, bool previous) noexcept {
    StaticMeshPortSocket local;
    local.location = Vec3::Zero();
    if (socket >= 0) {
        local = state.sockets[static_cast<usize>(socket)];
    }

    return SocketValue{handler.Position(local.location, previous),
                       handler.Rotation(local.rotation, previous),
                       handler.Scale(local.scale, previous)};
}

// 출력: Position xyz, Rotation xyzw, Scale xyz, Velocity xyz(13 성분). interpolated면 입력 1이
// Interp다.
ErrorCode TransformRows(const PlumeVmExternalContext& context, SocketList list, Space space,
                        bool interpolated) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    const float invDt = InvDeltaSeconds(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 socket = SocketAt(state, list, context.InputInt(0, row));
        const SocketValue now = SocketTransform(state, handler, socket, false);
        const SocketValue before = SocketTransform(state, handler, socket, true);
        const Vec3 velocity = socket >= 0 ? (now.position - before.position) * invDt : Vec3::Zero();
        SocketValue out = now;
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

// UE VMRandomSocket 꼴: 최대가 0 이상이면 RandRange(0, 최대)로 고른 차례의 소켓, 아니면 −1(난수
// 소비 없음).
ErrorCode RandomRows(const PlumeVmExternalContext& context, SocketList list) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const int32 count = list == SocketList::All ? SocketTotal(state)
                        : list == SocketList::Filtered
                            ? state.filteredSocketCount
                            : ListLength(state) - state.filteredSocketCount;
    const int32 maximum = count - 1;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 socket = -1;
        if (maximum >= 0) {
            PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
            socket = SocketAt(state, list, random.RandRange(0, maximum));
        }

        context.SetOutputInt(0, row, socket);
    }

    return ErrorCode::None;
}

ErrorCode ListRows(const PlumeVmExternalContext& context, SocketList list) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, SocketAt(state, list, context.InputInt(0, row)));
    }

    return ErrorCode::None;
}

} // namespace

ErrorCode GetSocketCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, SocketTotal(StateOf(context)));
}

ErrorCode GetFilteredSocketCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, StateOf(context).filteredSocketCount);
}

ErrorCode GetUnfilteredSocketCountRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    return CountRows(context, SocketTotal(state) - state.filteredSocketCount);
}

ErrorCode RandomSocketRows(const PlumeVmExternalContext& context) noexcept {
    return RandomRows(context, SocketList::All);
}

ErrorCode RandomFilteredSocketRows(const PlumeVmExternalContext& context) noexcept {
    return RandomRows(context, SocketList::Filtered);
}

ErrorCode RandomUnfilteredSocketRows(const PlumeVmExternalContext& context) noexcept {
    return RandomRows(context, SocketList::Unfiltered);
}

ErrorCode GetSocketTransformRows(const PlumeVmExternalContext& context) noexcept {
    return TransformRows(context, SocketList::All, Space::Local, false);
}

ErrorCode GetSocketTransformWSRows(const PlumeVmExternalContext& context) noexcept {
    return TransformRows(context, SocketList::All, Space::World, false);
}

ErrorCode GetSocketTransformWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return TransformRows(context, SocketList::All, Space::World, true);
}

ErrorCode GetFilteredSocketTransformRows(const PlumeVmExternalContext& context) noexcept {
    return TransformRows(context, SocketList::Filtered, Space::Local, false);
}

ErrorCode GetFilteredSocketTransformWSRows(const PlumeVmExternalContext& context) noexcept {
    return TransformRows(context, SocketList::Filtered, Space::World, false);
}

ErrorCode
GetFilteredSocketTransformWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return TransformRows(context, SocketList::Filtered, Space::World, true);
}

ErrorCode GetUnfilteredSocketTransformRows(const PlumeVmExternalContext& context) noexcept {
    return TransformRows(context, SocketList::Unfiltered, Space::Local, false);
}

ErrorCode GetUnfilteredSocketTransformWSRows(const PlumeVmExternalContext& context) noexcept {
    return TransformRows(context, SocketList::Unfiltered, Space::World, false);
}

ErrorCode
GetUnfilteredSocketTransformWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return TransformRows(context, SocketList::Unfiltered, Space::World, true);
}

ErrorCode GetFilteredSocketRows(const PlumeVmExternalContext& context) noexcept {
    return ListRows(context, SocketList::Filtered);
}

ErrorCode GetUnfilteredSocketRows(const PlumeVmExternalContext& context) noexcept {
    return ListRows(context, SocketList::Unfiltered);
}

} // namespace rocks::static_mesh_port_vm
