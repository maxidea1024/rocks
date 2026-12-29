#include "PlumePortRandom.h"
#include "SkeletalMeshPortFunctionShared.h"
#include "SkeletalMeshPortRowFunctions.h"

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Mesh/Common/MeshAliasTableData.h>
#include <Mesh/Common/MeshRenderSection.h>

// SkeletalMesh 포트 삼각형 함수다(Docs/Design/Plume/09-DataPorts/
// 09.21.6-Pu8g4SkeletalMeshFunctions.ko.md 삼각형 — UE NDISkeletalMesh_TriangleSampling.cpp
// RandomTriIndex·RandomTriCoord·GetTriCoordSkinnedData·VMGetSkinnedTriangleVertexData 꼴).
namespace rocks::skeletal_mesh_port_vm {

namespace {

// 입력 차례다: Coord(컴파일러 성분 차례 — BaryCoord xyz 다음 Tri) 다음 Interp 또는 UV Set.
// GetFilteredTriangle은 Index(int) 다음 BaryCoord xyz다.
constexpr uint32 CoordBaryInput = 0;
constexpr uint32 CoordTriangleInput = 3;
constexpr uint32 AfterCoordInput = 4;
constexpr uint32 FilteredIndexInput = 0;
constexpr uint32 FilteredBaryInput = 1;
// 표면 출력 다섯의 성분 수다(GetSkinnedTriangleVertexData 꼭짓점 하나).
constexpr uint32 SurfaceOutputs = 15;

constexpr Vec3 AxisX(1.0f, 0.0f, 0.0f);
constexpr Vec3 AxisY(0.0f, 1.0f, 0.0f);
constexpr Vec3 AxisZ(0.0f, 0.0f, 1.0f);

// Coord 출력(BaryCoord xyz, Tri)이다.
void SetCoord(const PlumeVmExternalContext& context, int32 row, int32 triangle,
              const Vec3& bary) noexcept {
    SetVec3(context, 0, row, bary);
    context.SetOutputInt(CoordTriangleInput, row, triangle);
}

// 표면 출력 다섯을 first부터 둔다(GetSkinnedTriangleVertexData의 꼭짓점마다 15 성분).
void SetSurfaceAt(const PlumeVmExternalContext& context, uint32 first, int32 row,
                  const Surface& value) noexcept {
    SetVec3(context, first, row, value.position);
    SetVec3(context, first + 3, row, value.velocity);
    SetVec3(context, first + 6, row, value.normal);
    SetVec3(context, first + 9, row, value.bitangent);
    SetVec3(context, first + 12, row, value.tangent);
}

int32 PickTable(PlumePortRandom& random, const MeshAliasTableData& table) noexcept {
    return random.PickAlias(table.probabilities.View(), table.aliases.View());
}

// 영역 하나에서 삼각형 하나다(UE FilterModeSingle 꼴 — 면적 가중이면 그 영역 표, 아니면 균등).
// 빈 영역은 −1이다(방어 — 초기화가 막는다, 9.21.6절).
int32 RegionTriangle(const SkeletalMeshRegionSampling& region, bool areaWeighted,
                     PlumePortRandom& random) noexcept {
    if (areaWeighted) {
        if (region.areaWeighted.probabilities.IsEmpty()) {
            return -1;
        }

        return region.triangles[static_cast<usize>(PickTable(random, region.areaWeighted))];
    }

    const int32 count = static_cast<int32>(region.triangles.Size());
    if (count == 0) {
        return -1;
    }

    return region.triangles[static_cast<usize>(random.RandRange(0, count - 1))];
}

// 필터 모드의 무작위 삼각형이다(9.21.6절 "필터 모드" — UE RandomTriIndex<Filter, Area>). 정점
// 창이 있을 때만 부른다.
int32 RandomFilteredTriangleIndex(const SkeletalMeshPortInstanceData& state,
                                  PlumePortRandom& random) noexcept {
    if (state.filterMode == SkeletalMeshPortFilterMode::SingleRegion) {
        return RegionTriangle(RegionAt(state, 0), state.areaWeighted, random);
    }

    if (state.filterMode == SkeletalMeshPortFilterMode::MultiRegion) {
        int32 slot = -1;
        if (state.areaWeighted) {
            if (state.regionTable.Count() == 0) {
                return -1;
            }

            slot = random.PickAlias(state.regionTable.Probabilities(), state.regionTable.Aliases());
        } else {
            slot = random.RandRange(0, static_cast<int32>(state.samplingRegions.Size()) - 1);
        }

        return RegionTriangle(RegionAt(state, static_cast<usize>(slot)), state.areaWeighted,
                              random);
    }

    if (state.areaWeighted) {
        const MeshAliasTableData& table =
            state.renderData->lods[static_cast<usize>(state.lodIndex)].areaWeightedSampling;
        return PickTable(random, table);
    }

    // 섹션 균등 뒤 그 섹션 안 균등(UE 분포 — 따름). 삼각형 없는 섹션은 −1(UE는 다음 섹션 첫
    // 삼각형 — 고침, PUD368 (v)).
    const Span<const MeshRenderSection> sections = state.lod->Sections();
    if (sections.IsEmpty()) {
        return -1;
    }

    const MeshRenderSection& section =
        sections[static_cast<usize>(random.RandRange(0, static_cast<int32>(sections.Size()) - 1))];
    if (section.triangleCount == 0) {
        return -1;
    }

    return static_cast<int32>(section.firstIndex / 3) +
           random.RandRange(0, static_cast<int32>(section.triangleCount) - 1);
}

// RandomTriCoord·RandomFilteredTriangle: 삼각형 다음 무게중심(모두 RandomInfo 난수 — UE는
// 무게중심만 비결정 stream, 고침 PUD368 (k)).
ErrorCode RandomFilteredRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool readable = HasVertices(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        if (!readable) {
            SetCoord(context, row, -1, Vec3::Zero());
            continue;
        }

        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        const int32 triangle = RandomFilteredTriangleIndex(state, random);
        SetCoord(context, row, triangle, random.RandomBarycentricCoord());
    }

    return ErrorCode::None;
}

// 필터 목록 차례 index의 삼각형이다(UE GetFilteredTriangleAt<Filter, Area>). index는 0 이상이다.
int32 FilteredTriangleAt(const SkeletalMeshPortInstanceData& state, int32 index) noexcept {
    if (state.filterMode == SkeletalMeshPortFilterMode::SingleRegion) {
        const SkeletalMeshRegionSampling& region = RegionAt(state, 0);
        const int32 count = static_cast<int32>(region.triangles.Size());
        if (count == 0) {
            return -1;
        }

        return region.triangles[static_cast<usize>(index < count - 1 ? index : count - 1)];
    }

    if (state.filterMode == SkeletalMeshPortFilterMode::MultiRegion) {
        for (usize slot = 0; slot < state.samplingRegions.Size(); ++slot) {
            const SkeletalMeshRegionSampling& region = RegionAt(state, slot);
            const int32 count = static_cast<int32>(region.triangles.Size());
            if (index < count) {
                return region.triangles[static_cast<usize>(index)];
            }

            index -= count;
        }

        return 0;
    }

    if (state.areaWeighted) {
        return index;
    }

    // 섹션을 차례로 넘는다: 그 섹션 첫 삼각형 + 나머지(UE는 섹션 첫 index를 더함 — 고침, PUD368
    // (m)).
    for (const MeshRenderSection& section : state.lod->Sections()) {
        const int32 count = static_cast<int32>(section.triangleCount);
        if (index < count) {
            return static_cast<int32>(section.firstIndex / 3) + index;
        }

        index -= count;
    }

    return 0;
}

int32 FilteredTriangleCount(const SkeletalMeshPortInstanceData& state) noexcept {
    if (!HasVertices(state)) {
        return 0;
    }

    if (state.filterMode == SkeletalMeshPortFilterMode::None) {
        if (state.areaWeighted) {
            return static_cast<int32>(state.renderData->lods[static_cast<usize>(state.lodIndex)]
                                          .areaWeightedSampling.probabilities.Size());
        }

        int32 total = 0;
        for (const MeshRenderSection& section : state.lod->Sections()) {
            total += static_cast<int32>(section.triangleCount);
        }

        return total;
    }

    int32 total = 0;
    for (usize slot = 0; slot < state.samplingRegions.Size(); ++slot) {
        total += static_cast<int32>(RegionAt(state, slot).triangles.Size());
    }

    return total;
}

// 표면 값 하나(지금·이전 위치, 지금 기저와 이전 기저 — 변환 뒤)다.
struct TriangleSample {
    Vec3 position;
    Vec3 previous;
    Basis basis;
    Basis previousBasis;
};

TriangleSample SampleTriangle(const SurfaceReader& reader, const Handler& handler,
                              const Corners& corners, const Vec3& bary,
                              bool needPreviousBasis) noexcept {
    const uint32 a = corners.index[0];
    const uint32 b = corners.index[1];
    const uint32 c = corners.index[2];
    TriangleSample sample;
    sample.position = handler.Position(Barycentric(
        reader.Position(a, false), reader.Position(b, false), reader.Position(c, false), bary));
    sample.previous =
        handler.Position(Barycentric(reader.Position(a, true), reader.Position(b, true),
                                     reader.Position(c, true), bary),
                         true);
    const Basis ba = reader.BasisAt(a, false);
    const Basis bb = reader.BasisAt(b, false);
    const Basis bc = reader.BasisAt(c, false);
    sample.basis = Basis{handler.UnitVector(Barycentric(ba.x, bb.x, bc.x, bary)),
                         handler.UnitVector(Barycentric(ba.y, bb.y, bc.y, bary)),
                         handler.UnitVector(Barycentric(ba.z, bb.z, bc.z, bary))};
    if (needPreviousBasis) {
        const Basis pa = reader.BasisAt(a, true);
        const Basis pb = reader.BasisAt(b, true);
        const Basis pc = reader.BasisAt(c, true);
        sample.previousBasis = Basis{handler.UnitVector(Barycentric(pa.x, pb.x, pc.x, bary), true),
                                     handler.UnitVector(Barycentric(pa.y, pb.y, pc.y, bary), true),
                                     handler.UnitVector(Barycentric(pa.z, pb.z, pc.z, bary), true)};
    }

    return sample;
}

// GetSkinnedTriangleData(·WS·Interpolated·WSInterpolated): 범위 밖 삼각형은 (0, (1, 0, 0))(UE
// 그대로). 속도는 Lerp하지 않은 지금·이전 위치(고침, PUD368 (j)), 보간 기저는 이전 기저를 이전
// 변환으로(고침, PUD368 (q)), 기저는 안전 정규화. 출력 Normal = Z, Binormal = Y, Tangent = X.
ErrorCode SkinnedTriangleRows(const PlumeVmExternalContext& context, Space space,
                              bool interpolated) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    const float invDt = InvDeltaSeconds(state);
    if (!HasVertices(state)) {
        const Vec3 now = handler.Position(Vec3::Zero());
        const Vec3 before = handler.Position(Vec3::Zero(), true);
        for (int32 row = 0; row < context.RowCount(); ++row) {
            Surface surface;
            surface.position =
                interpolated ? Lerp(before, now, context.InputFloat(AfterCoordInput, row)) : now;
            surface.velocity = (now - before) * invDt;
            surface.normal = AxisZ;
            surface.bitangent = AxisY;
            surface.tangent = AxisX;
            SetSurface(context, row, surface);
        }

        return ErrorCode::None;
    }

    const SurfaceReader reader(state);
    const int32 triangles = TriangleTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 triangle = context.InputInt(CoordTriangleInput, row);
        Vec3 bary = InputVec3(context, CoordBaryInput, row);
        if (triangle < 0 || triangle >= triangles) {
            triangle = 0;
            bary = AxisX;
        }

        const TriangleSample sample = SampleTriangle(
            reader, handler, TriangleCorners(reader.Lod(), triangle), bary, interpolated);
        Surface surface;
        surface.position = sample.position;
        surface.velocity = (sample.position - sample.previous) * invDt;
        Basis basis = sample.basis;
        if (interpolated) {
            const float interp = context.InputFloat(AfterCoordInput, row);
            surface.position = Lerp(sample.previous, sample.position, interp);
            basis.x = Lerp(sample.previousBasis.x, basis.x, interp);
            basis.y = Lerp(sample.previousBasis.y, basis.y, interp);
            basis.z = Lerp(sample.previousBasis.z, basis.z, interp);
        }

        surface.normal = SafeNormal(basis.z);
        surface.bitangent = SafeNormal(basis.y);
        surface.tangent = SafeNormal(basis.x);
        SetSurface(context, row, surface);
    }

    return ErrorCode::None;
}

// GetSkinnedTriangleVertexData(·…): 삼각형 clamp(UE는 자르지 않음 — 고침, PUD368 (r)). 꼭짓점마다
// 위치·속도, 기저는 지금 기저의 단위 벡터 변환(정규화 없음 — UE 그대로). 출력 Normal = Z,
// Binormal = Y, Tangent = X(UE는 Normal·Tangent가 바뀜 — 고침, PUD368 (s)).
ErrorCode SkinnedTriangleVertexRows(const PlumeVmExternalContext& context, Space space,
                                    bool interpolated) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    const float invDt = InvDeltaSeconds(state);
    if (!HasVertices(state)) {
        const Vec3 now = handler.Position(Vec3::Zero());
        const Vec3 before = handler.Position(Vec3::Zero(), true);
        for (int32 row = 0; row < context.RowCount(); ++row) {
            Surface surface;
            surface.position = interpolated ? Lerp(before, now, context.InputFloat(1, row)) : now;
            surface.velocity = (now - before) * invDt;
            surface.normal = AxisZ;
            surface.bitangent = AxisY;
            surface.tangent = AxisX;
            for (uint32 k = 0; k < 3; ++k) {
                SetSurfaceAt(context, k * SurfaceOutputs, row, surface);
            }
        }

        return ErrorCode::None;
    }

    const SurfaceReader reader(state);
    const int32 triangles = TriangleTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const Corners corners =
            TriangleCorners(reader.Lod(), ClampIndex(context.InputInt(0, row), triangles));
        for (uint32 k = 0; k < 3; ++k) {
            const uint32 vertex = corners.index[k];
            const Vec3 now = handler.Position(reader.Position(vertex, false));
            const Vec3 before = handler.Position(reader.Position(vertex, true), true);
            const Basis basis = reader.BasisAt(vertex, false);
            Surface surface;
            surface.position = interpolated ? Lerp(before, now, context.InputFloat(1, row)) : now;
            surface.velocity = (now - before) * invDt;
            surface.normal = handler.UnitVector(basis.z);
            surface.bitangent = handler.UnitVector(basis.y);
            surface.tangent = handler.UnitVector(basis.x);
            SetSurfaceAt(context, k * SurfaceOutputs, row, surface);
        }
    }

    return ErrorCode::None;
}

} // namespace

ErrorCode RandomTriCoordRows(const PlumeVmExternalContext& context) noexcept {
    return RandomFilteredRows(context);
}

ErrorCode RandomFilteredTriangleRows(const PlumeVmExternalContext& context) noexcept {
    return RandomFilteredRows(context);
}

// UE는 tri ≥ 0을 보지 않는다(고침, PUD368 (l)).
ErrorCode IsValidTriCoordRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int64 indices = HasVertices(state) ? static_cast<int64>(state.lod->IndexCount()) : 0;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int64 triangle = context.InputInt(CoordTriangleInput, row);
        SetBool(context, 0, row, triangle >= 0 && triangle * 3 + 2 < indices);
    }

    return ErrorCode::None;
}

// 필터와 무관하다: LOD 전체 면적 표가 있으면 그 표, 아니면 균등(섹션 무시 — UE 그대로).
ErrorCode RandomTriangleRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 triangles = TriangleTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        if (triangles <= 0) {
            SetCoord(context, row, -1, Vec3::Zero());
            continue;
        }

        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        const MeshAliasTableData& table =
            state.renderData->lods[static_cast<usize>(state.lodIndex)].areaWeightedSampling;
        const int32 triangle = table.probabilities.IsEmpty() ? random.RandRange(0, triangles - 1)
                                                             : PickTable(random, table);
        SetCoord(context, row, triangle, random.RandomBarycentricCoord());
    }

    return ErrorCode::None;
}

ErrorCode GetTriangleCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, TriangleTotal(StateOf(context)));
}

ErrorCode GetFilteredTriangleCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, FilteredTriangleCount(StateOf(context)));
}

// 음수 index는 0(UE는 영역 모드에서 배열 밖 — PUD350). 결과는 [0, 삼각형 − 1]로 자른다(−1은
// 그대로). bary는 입력 그대로다.
ErrorCode GetFilteredTriangleRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool readable = HasVertices(state);
    const int32 triangles = TriangleTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const Vec3 bary = InputVec3(context, FilteredBaryInput, row);
        if (!readable) {
            SetCoord(context, row, -1, bary);
            continue;
        }

        const int32 index = context.InputInt(FilteredIndexInput, row);
        int32 triangle = FilteredTriangleAt(state, index < 0 ? 0 : index);
        if (triangle != -1) {
            triangle = ClampIndex(triangle, triangles);
        }

        SetCoord(context, row, triangle, bary);
    }

    return ErrorCode::None;
}

// bind 위치·기저(UE는 Normal에 X, Tangent에 Z — 고침, PUD368 (o)). 정점 창이 없으면 0·Z·Y·X축.
ErrorCode GetTriangleDataRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool readable = HasVertices(state);
    const int32 triangles = TriangleTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        if (!readable) {
            SetVec3(context, 0, row, Vec3::Zero());
            SetVec3(context, 3, row, AxisZ);
            SetVec3(context, 6, row, AxisY);
            SetVec3(context, 9, row, AxisX);
            continue;
        }

        const SkinnedMeshLodVertices& lod = state.lod.Value();
        const Vec3 bary = InputVec3(context, CoordBaryInput, row);
        const Corners corners =
            TriangleCorners(lod, ClampIndex(context.InputInt(CoordTriangleInput, row), triangles));
        const Basis a = ReferenceBasis(lod, corners.index[0]);
        const Basis b = ReferenceBasis(lod, corners.index[1]);
        const Basis c = ReferenceBasis(lod, corners.index[2]);
        SetVec3(context, 0, row,
                Barycentric(lod.Position(corners.index[0]), lod.Position(corners.index[1]),
                            lod.Position(corners.index[2]), bary));
        SetVec3(context, 3, row, Barycentric(a.z, b.z, c.z, bary));
        SetVec3(context, 6, row, Barycentric(a.y, b.y, c.y, bary));
        SetVec3(context, 9, row, Barycentric(a.x, b.x, c.x, bary));
    }

    return ErrorCode::None;
}

// GetTriangleIndices·GetTriCoordVertices(UE가 같은 함수에 결합): 입력 삼각형 번호 하나.
ErrorCode GetTriangleIndicesRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool readable = HasVertices(state);
    const int32 triangles = TriangleTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Corners corners;
        if (readable) {
            corners =
                TriangleCorners(state.lod.Value(), ClampIndex(context.InputInt(0, row), triangles));
        }

        for (uint32 k = 0; k < 3; ++k) {
            context.SetOutputInt(k, row, static_cast<int32>(corners.index[k]));
        }
    }

    return ErrorCode::None;
}

ErrorCode GetSkinnedTriangleDataRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedTriangleRows(context, Space::Local, false);
}

ErrorCode GetSkinnedTriangleDataWSRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedTriangleRows(context, Space::World, false);
}

ErrorCode GetSkinnedTriangleDataInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedTriangleRows(context, Space::Local, true);
}

ErrorCode GetSkinnedTriangleDataWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedTriangleRows(context, Space::World, true);
}

ErrorCode GetSkinnedTriangleVertexDataRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedTriangleVertexRows(context, Space::Local, false);
}

ErrorCode GetSkinnedTriangleVertexDataWSRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedTriangleVertexRows(context, Space::World, false);
}

ErrorCode
GetSkinnedTriangleVertexDataInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedTriangleVertexRows(context, Space::Local, true);
}

ErrorCode
GetSkinnedTriangleVertexDataWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return SkinnedTriangleVertexRows(context, Space::World, true);
}

// 세 정점 색의 bary 보간(sRGB 풀기 없음 — UE ReinterpretAsLinear). 색이 없으면 흰색이다.
ErrorCode GetTriColorRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const bool readable = HasVertices(state) && state.lod->HasColors();
    const int32 triangles = TriangleTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        LinearColor color(1.0f, 1.0f, 1.0f, 1.0f);
        if (readable) {
            const SkinnedMeshLodVertices& lod = state.lod.Value();
            const Vec3 bary = InputVec3(context, CoordBaryInput, row);
            const Corners corners = TriangleCorners(
                lod, ClampIndex(context.InputInt(CoordTriangleInput, row), triangles));
            color = lod.VertexColor(corners.index[0]).ReinterpretAsLinear() * bary.x;
            color = color + lod.VertexColor(corners.index[1]).ReinterpretAsLinear() * bary.y;
            color = color + lod.VertexColor(corners.index[2]).ReinterpretAsLinear() * bary.z;
        }

        SetColor(context, 0, row, color);
    }

    return ErrorCode::None;
}

// UV set은 [0, 채널 − 1]로 자른다. 채널이 0인 LOD는 0이다(PUD350).
ErrorCode GetTriUVRows(const PlumeVmExternalContext& context) noexcept {
    const SkeletalMeshPortInstanceData& state = StateOf(context);
    const int32 channels = UvChannelTotal(state);
    const int32 triangles = TriangleTotal(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Vec2 uv = Vec2::Zero();
        if (channels > 0) {
            const SkinnedMeshLodVertices& lod = state.lod.Value();
            const Vec3 bary = InputVec3(context, CoordBaryInput, row);
            const Corners corners = TriangleCorners(
                lod, ClampIndex(context.InputInt(CoordTriangleInput, row), triangles));
            const uint32 set =
                static_cast<uint32>(ClampIndex(context.InputInt(AfterCoordInput, row), channels));
            uv = lod.TexCoord(set, corners.index[0]) * bary.x;
            uv = uv + lod.TexCoord(set, corners.index[1]) * bary.y;
            uv = uv + lod.TexCoord(set, corners.index[2]) * bary.z;
        }

        SetVec2(context, 0, row, uv);
    }

    return ErrorCode::None;
}

} // namespace rocks::skeletal_mesh_port_vm
