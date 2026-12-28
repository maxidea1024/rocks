#include "PlumePortRandom.h"
#include "StaticMeshPortFunctionShared.h"
#include "StaticMeshPortRowFunctions.h"

// StaticMesh 포트 정점 함수다(Docs/Design/Plume/09-DataPorts/09.20.7-Pu8g3StaticMeshFunctions.ko.md
// 정점 — UE
// VMIsValidVertex·VMRandomVertex·VMGetVertex(·Interpolated)·VMGetVertexColor·VMGetVertexUV).
namespace rocks::static_mesh_port_vm {

namespace {

// UE VMGetVertex·VMGetVertexInterpolated다. interpolated면 입력 1이 Interp다.
ErrorCode VertexRows(const PlumeVmExternalContext& context, Space space,
                     bool interpolated) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    const int32 positions = PositionCount(state);
    if (positions > 0 && positions == TangentCount(state)) {
        const float invDt = InvDeltaSeconds(state);
        for (int32 row = 0; row < context.RowCount(); ++row) {
            const uint32 vertex =
                static_cast<uint32>(ClampIndex(context.InputInt(0, row), positions));
            const Vec3 local = state.lod->Position(vertex);
            const Vec3 position = handler.Position(local);
            const Vec3 previous = handler.Position(local, true);
            Surface surface;
            surface.velocity = (position - previous) * invDt;
            const Basis basis = VertexBasis(*state.lod, vertex);
            Basis axes = TransformAndEnsureValid(handler, basis);
            if (interpolated) {
                // 로컬 기저를 지금·이전 역전치로 한 번씩 변환해 섞는다(UE는 이미 변환한 기저를 한
                // 번 더 변환한다 — 고침, PUD349).
                const float interp = context.InputFloat(1, row);
                const Basis before = TransformAndEnsureValid(handler, basis, true);
                axes.x = Lerp(before.x, axes.x, interp);
                axes.y = Lerp(before.y, axes.y, interp);
                axes.z = Lerp(before.z, axes.z, interp);
                surface.position = Lerp(previous, position, interp);
            } else {
                surface.position = position;
            }

            surface.normal = axes.z;
            surface.bitangent = axes.y;
            surface.tangent = axes.x;
            SetSurface(context, row, surface);
        }

        return ErrorCode::None;
    }

    Surface fallback;
    fallback.position = handler.Position(Vec3::Zero());
    fallback.tangent = handler.UnitVector(Vec3(1.0f, 0.0f, 0.0f));
    fallback.bitangent = handler.UnitVector(Vec3(0.0f, 1.0f, 0.0f));
    fallback.normal = handler.UnitVector(Vec3(0.0f, 0.0f, 1.0f));
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetSurface(context, row, fallback);
    }

    return ErrorCode::None;
}

// 옛 GetVertexPosition: clamp(v)의 위치(위치가 없으면 handler(0)).
ErrorCode DeprecatedVertexPositionRows(const PlumeVmExternalContext& context,
                                       Space space) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    const int32 positions = PositionCount(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Vec3 local = Vec3::Zero();
        if (positions > 0) {
            local = state.lod->Position(
                static_cast<uint32>(ClampIndex(context.InputInt(0, row), positions)));
        }

        SetVec3(context, 0, row, handler.Position(local));
    }

    return ErrorCode::None;
}

} // namespace

ErrorCode IsValidVertexRows(const PlumeVmExternalContext& context) noexcept {
    const int32 positions = PositionCount(StateOf(context));
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 vertex = context.InputInt(0, row);
        SetBool(context, 0, row, vertex >= 0 && vertex < positions);
    }

    return ErrorCode::None;
}

ErrorCode RandomVertexRows(const PlumeVmExternalContext& context) noexcept {
    const int32 positions = PositionCount(StateOf(context));
    const int32 maximum = positions - 1 > 0 ? positions - 1 : 0;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        context.SetOutputInt(0, row, random.RandRange(0, maximum));
    }

    return ErrorCode::None;
}

ErrorCode GetVertexCountRows(const PlumeVmExternalContext& context) noexcept {
    const int32 positions = PositionCount(StateOf(context));
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, positions);
    }

    return ErrorCode::None;
}

ErrorCode GetVertexRows(const PlumeVmExternalContext& context) noexcept {
    return VertexRows(context, Space::Local, false);
}

ErrorCode GetVertexWSRows(const PlumeVmExternalContext& context) noexcept {
    return VertexRows(context, Space::World, false);
}

ErrorCode GetVertexWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return VertexRows(context, Space::World, true);
}

ErrorCode GetVertexColorRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const int32 colors = ColorCount(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        LinearColor color(1.0f, 1.0f, 1.0f, 1.0f);
        if (colors > 0) {
            const uint32 vertex = static_cast<uint32>(ClampIndex(context.InputInt(0, row), colors));
            color = LinearColor::FromSRGB(state.lod->VertexColor(vertex));
        }

        SetColor(context, 0, row, color);
    }

    return ErrorCode::None;
}

ErrorCode GetVertexUVRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const int32 vertices = UvVertexCount(state);
    const int32 channels = UvChannelCount(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Vec2 uv = Vec2::Zero();
        if (vertices > 0 && channels > 0) {
            const uint32 vertex =
                static_cast<uint32>(ClampIndex(context.InputInt(0, row), vertices));
            const uint32 set = static_cast<uint32>(ClampIndex(context.InputInt(1, row), channels));
            uv = state.lod->TexCoord(set, vertex);
        }

        SetVec2(context, 0, row, uv);
    }

    return ErrorCode::None;
}

ErrorCode DeprecatedGetVertexPositionRows(const PlumeVmExternalContext& context) noexcept {
    return DeprecatedVertexPositionRows(context, Space::Local);
}

ErrorCode DeprecatedGetVertexPositionWSRows(const PlumeVmExternalContext& context) noexcept {
    return DeprecatedVertexPositionRows(context, Space::World);
}

} // namespace rocks::static_mesh_port_vm
