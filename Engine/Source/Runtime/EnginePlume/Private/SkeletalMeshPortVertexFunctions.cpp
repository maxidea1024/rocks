#include "PlumePortRandom.h"
#include "SkeletalMeshPortFunctionShared.h"
#include "SkeletalMeshPortRowFunctions.h"

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

// SkeletalMesh 포트 정점 함수다(Docs/Design/Plume/09-DataPorts/
// 09.21.6-Pu8g4SkeletalMeshFunctions.ko.md 정점 — UE NDISkeletalMesh_VertexSampling.cpp
// GetVertexData·GetVertexSkinnedData·RandomFilteredVertIndex·GetFilteredVertexAt 꼴).
namespace rocks::skeletal_mesh_port_vm {

namespace {

constexpr Vec3 AxisX(1.0f, 0.0f, 0.0f);
constexpr Vec3 AxisY(0.0f, 1.0f, 0.0f);
constexpr Vec3 AxisZ(0.0f, 0.0f, 1.0f);

// GetSkinnedVertexData(·WS·Interpolated·InterpolatedWS): 입력 Vertex(int) 다음 Interp. 속도는
// Lerp하지 않은 지금·이전 위치와 프레임 dt(dt 0이면 0 — 고침, PUD368 (i)(y)), 기저는 지금 기저의
// 단위 벡터 변환(정규화 없음 — UE 그대로). 정점 창이 없으면 위치 = handler(0), 속도 0, 단위축.
ErrorCode SkinnedVertexRows(const PlumeVmExternalContext& context, Space space,
                            bool interpolated) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    if (!HasVertices(state)) {
        Surface fallback;
        fallback.position = handler.Position(Vec3::Zero());
        fallback.velocity = Vec3::Zero();
        fallback.normal = AxisZ;
        fallback.bitangent = AxisY;
        fallback.tangent = AxisX;
        for (int32 row = 0; row < context.RowCount(); ++row) {
            SetSurface(context, row, fallback);
        }

        return ErrorCode::None;
    }

    const float invDt = InvDeltaSeconds(state);
    const SurfaceReader reader(state);
    const int32 vertices = VertexTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const uint32 vertex = static_cast<uint32>(ClampIndex(context.InputInt(0, row), vertices));
        const Vec3 now = handler.Position(reader.Position(vertex, false));
        const Vec3 before = handler.Position(reader.Position(vertex, true), true);
        const Basis basis = reader.BasisAt(vertex, false);
        Surface surface;
        surface.position = interpolated ? Lerp(before, now, context.InputFloat(1, row)) : now;
        surface.velocity = (now - before) * invDt;
        surface.normal = handler.UnitVector(basis.z);
        surface.bitangent = handler.UnitVector(basis.y);
        surface.tangent = handler.UnitVector(basis.x);
        SetSurface(context, row, surface);
    }

    return ErrorCode::None;
}

// 무작위 정점 하나다(UE RandomFilteredVertIndex<Filter>). 빈 영역은 −1이다(방어 — UE는 배열 밖,
// PUD350). 정점 창이 있을 때만 부른다.
int32 RandomFilteredVertexIndex(const SkeletalMeshPortInstanceData& state,
                                PlumePortRandom& random) noexcept {
    if (state.filterMode == SkeletalMeshPortFilterMode::None) {
        return random.RandRange(0, VertexTotal(state) - 1);
    }

    usize slot = 0;
    if (state.filterMode == SkeletalMeshPortFilterMode::MultiRegion) {
        slot = static_cast<usize>(
            random.RandRange(0, static_cast<int32>(state.samplingRegions.Size()) - 1));
    }

    const SkeletalMeshRegionSampling& region = RegionAt(state, slot);
    const int32 count = static_cast<int32>(region.vertices.Size());
    if (count == 0) {
        return -1;
    }

    return region.vertices[static_cast<usize>(random.RandRange(0, count - 1))];
}

int32 FilteredVertexCount(const SkeletalMeshPortInstanceData& state) noexcept {
    if (!HasVertices(state)) {
        return 0;
    }

    if (state.filterMode == SkeletalMeshPortFilterMode::None) {
        return VertexTotal(state);
    }

    int32 total = 0;
    for (usize slot = 0; slot < state.samplingRegions.Size(); ++slot) {
        total += static_cast<int32>(RegionAt(state, slot).vertices.Size());
    }

    return total;
}

// 필터 목록 차례 index의 정점이다(UE GetFilteredVertexAt<Filter>): 없음 = index 그대로(자르지
// 않음 — UE 그대로), 하나 = 영역 정점[clamp], 여럿 = 차례로 넘음(끝을 넘으면 0 — UE 그대로, 음수는
// 0으로 자른 뒤).
int32 FilteredVertexAt(const SkeletalMeshPortInstanceData& state, int32 index) noexcept {
    if (state.filterMode == SkeletalMeshPortFilterMode::None) {
        return index;
    }

    if (state.filterMode == SkeletalMeshPortFilterMode::SingleRegion) {
        const SkeletalMeshRegionSampling& region = RegionAt(state, 0);
        const int32 count = static_cast<int32>(region.vertices.Size());
        if (count == 0) {
            return -1;
        }

        return region.vertices[static_cast<usize>(ClampIndex(index, count))];
    }

    int32 remaining = index < 0 ? 0 : index;
    for (usize slot = 0; slot < state.samplingRegions.Size(); ++slot) {
        const SkeletalMeshRegionSampling& region = RegionAt(state, slot);
        const int32 count = static_cast<int32>(region.vertices.Size());
        if (remaining < count) {
            return region.vertices[static_cast<usize>(remaining)];
        }

        remaining -= count;
    }

    return 0;
}

ErrorCode IsValidVertexCountRows(const PlumeVmExternalContext& context) noexcept {
    const int32 vertices = VertexTotal(StateOf(context));
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 vertex = context.InputInt(0, row);
        SetBool(context, 0, row, vertex >= 0 && vertex < vertices);
    }

    return ErrorCode::None;
}

} // namespace

// bind 위치와 Z·Y·X(UE 매핑 맞음). 정점 창이 없으면 모두 0이다(UE 그대로).
ErrorCode GetVertexDataRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool readable = HasVertices(state);
    const int32 vertices = VertexTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        if (!readable) {
            for (uint32 output = 0; output < 12; output += 3) {
                SetVec3(context, output, row, Vec3::Zero());
            }

            continue;
        }

        const SkinnedMeshLodVertices& lod = state.lod.Value();
        const uint32 vertex = static_cast<uint32>(ClampIndex(context.InputInt(0, row), vertices));
        const Basis basis = ReferenceBasis(lod, vertex);
        SetVec3(context, 0, row, lod.Position(vertex));
        SetVec3(context, 3, row, basis.z);
        SetVec3(context, 6, row, basis.y);
        SetVec3(context, 9, row, basis.x);
    }

    return ErrorCode::None;
}

ErrorCode GetSkinnedVertexDataRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedVertexRows(context, Space::Local, false);
}

ErrorCode GetSkinnedVertexDataWSRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedVertexRows(context, Space::World, false);
}

ErrorCode GetSkinnedVertexDataInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedVertexRows(context, Space::Local, true);
}

ErrorCode GetSkinnedVertexDataInterpolatedWSRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedVertexRows(context, Space::World, true);
}

// v = clamp(v, 0, 정점 − 1)의 색(sRGB 풀기 없음 — UE ReinterpretAsLinear). UE는 Clamp 인자가
// 바뀌어 음수가 배열 밖이다(고침, PUD368 (w)). 색이 없으면 흰색이다.
ErrorCode GetVertexColorRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool readable = HasVertices(state) && state.lod->HasColors();
    const int32 vertices = VertexTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        LinearColor color(1.0f, 1.0f, 1.0f, 1.0f);
        if (readable) {
            const uint32 vertex =
                static_cast<uint32>(ClampIndex(context.InputInt(0, row), vertices));
            color = state.lod->VertexColor(vertex).ReinterpretAsLinear();
        }

        SetColor(context, 0, row, color);
    }

    return ErrorCode::None;
}

// 입력 Vertex 다음 UV Set. UV set은 [0, 채널 − 1]로 자른다(UE는 자르지 않음 — 고침, PUD368 (x)).
// 채널이 0이면 0이다.
ErrorCode GetVertexUVRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 channels = UvChannelTotal(state);
    const int32 vertices = VertexTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Vec2 uv = Vec2::Zero();
        if (channels > 0) {
            const uint32 vertex =
                static_cast<uint32>(ClampIndex(context.InputInt(0, row), vertices));
            const uint32 set = static_cast<uint32>(ClampIndex(context.InputInt(1, row), channels));
            uv = state.lod->TexCoord(set, vertex);
        }

        SetVec2(context, 0, row, uv);
    }

    return ErrorCode::None;
}

// 0 ≤ v < 정점 수(UE는 음수가 참 — 고침, PUD368 (t)).
ErrorCode IsValidVertexRows(const PlumeVmExternalContext& context) noexcept {
    return IsValidVertexCountRows(context);
}

ErrorCode RandomVertexRows(const PlumeVmExternalContext& context) noexcept {
    const int32 vertices = VertexTotal(StateOf(context));
    for (int32 row = 0; row < context.RowCount(); ++row) {
        if (vertices <= 0) {
            context.SetOutputInt(0, row, -1);
            continue;
        }

        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        context.SetOutputInt(0, row, random.RandRange(0, vertices - 1));
    }

    return ErrorCode::None;
}

ErrorCode GetVertexCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, VertexTotal(StateOf(context)));
}

// 필터를 보지 않는다(UE 그대로 — 메시 정점 수와 비교, 음수만 고침 (t)).
ErrorCode IsValidFilteredVertexRows(const PlumeVmExternalContext& context) noexcept {
    return IsValidVertexCountRows(context);
}

ErrorCode RandomFilteredVertexRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool readable = HasVertices(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        if (!readable) {
            context.SetOutputInt(0, row, -1);
            continue;
        }

        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        context.SetOutputInt(0, row, RandomFilteredVertexIndex(state, random));
    }

    return ErrorCode::None;
}

ErrorCode GetFilteredVertexCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, FilteredVertexCount(StateOf(context)));
}

ErrorCode GetFilteredVertexRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool readable = HasVertices(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row,
                             readable ? FilteredVertexAt(state, context.InputInt(0, row)) : -1);
    }

    return ErrorCode::None;
}

} // namespace rocks::skeletal_mesh_port_vm
