#include "PlumePortRandom.h"
#include "StaticMeshPortFunctionShared.h"
#include "StaticMeshPortRowFunctions.h"

#include <Core/Math/WeightedAliasTable.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>

// StaticMesh 포트 삼각형
// 함수다(Docs/Design/Plume/09-DataPorts/09.20.7-Pu8g3StaticMeshFunctions.ko.md 삼각형·옛 함수 — UE
// VMRandomTriangle·VMGetTriangle(·Interpolated)·VMGetTriangleColor·UV·Indices, FStaticMeshCpuHelper
// RandomUniformTriangle 1556–1583).
namespace rocks::static_mesh_port_vm {

namespace {

// 입력 차례다: GetTriangle 꼴은 Triangle(int) 다음 BaryCoord xyz, 옛 Coord 꼴은 BaryCoord xyz 다음
// Tri(엔진 struct 성분 차례 — float 먼저).
constexpr uint32 TriangleInput = 0;
constexpr uint32 BaryInput = 1;
constexpr uint32 AfterBaryInput = 4;
constexpr uint32 CoordBaryInput = 0;
constexpr uint32 CoordTriangleInput = 3;

struct Corners {
    uint32 index0 = 0;
    uint32 index1 = 0;
    uint32 index2 = 0;
};

Corners TriangleCorners(const StaticMeshLodVertices& lod, int32 triangle) noexcept {
    const usize first = static_cast<usize>(triangle) * 3;
    return Corners{lod.Index(first), lod.Index(first + 1), lod.Index(first + 2)};
}

// 무리 [begin, end)의 섹션 정보다(걸러진 무리 = [0, F), 나머지 = [F, 목록 길이)).
struct Group {
    usize begin = 0;
    usize end = 0;
    int32 triangles = 0;
};

Group FilteredGroup(const StaticMeshPortInstanceData& state) noexcept {
    return Group{0, static_cast<usize>(state.filteredSectionCount), state.filteredTriangleCount};
}

Group UnfilteredGroup(const StaticMeshPortInstanceData& state) noexcept {
    return Group{static_cast<usize>(state.filteredSectionCount), state.sectionInfos.Size(),
                 state.unfilteredTriangleCount};
}

// 저장된 alias 표에서 고른다. UE GetEntryIndex(Rand, Rand)의 인자 평가가 오른쪽부터라 비교 난수
// r1을 먼저, 칸 난수 r0를 다음에 뽑는다(9.20.7절 alias 표 뽑기의 난수 차례 — PUD356).
int32 PickTable(PlumePortRandom& random, const MeshAliasTableData& table) noexcept {
    const float r1 = random.Rand();
    const float r0 = random.Rand();
    return math::PickWeightedAlias(table.probabilities.View(), table.aliases.View(), r0, r1);
}

// 섹션 section 안 삼각형을 넓이로 고른다(UE RandomSectionUniformTriangle — 표가 비면 삼각형 0).
int32 PickSectionTriangle(PlumePortRandom& random, const StaticMeshRenderLod& lod,
                          int32 section) noexcept {
    const StaticMeshAreaSampling& sampling = lod.areaWeightedSampling;
    if (section < 0 || static_cast<usize>(section) >= sampling.sectionTriangles.Size()) {
        return 0;
    }

    const MeshAliasTableData& table = sampling.sectionTriangles[static_cast<usize>(section)];
    if (table.probabilities.IsEmpty()) {
        return 0;
    }

    const int32 triangle = PickTable(random, table);
    return static_cast<int32>(lod.sections[static_cast<usize>(section)].firstIndex / 3) + triangle;
}

// 전체 메시에서 삼각형 하나다(UE RandomUniformTriangle·RandRange).
int32 RandomMeshTriangle(const StaticMeshPortInstanceData& state,
                         PlumePortRandom& random) noexcept {
    if (state.areaWeighted && state.renderLod != nullptr) {
        const MeshAliasTableData& sections = state.renderLod->areaWeightedSampling.sections;
        const int32 section = sections.probabilities.IsEmpty() ? 0 : PickTable(random, sections);
        return PickSectionTriangle(random, *state.renderLod, section);
    }

    const int32 triangles = TriangleCount(state);
    return random.RandRange(0, triangles - 1 > 0 ? triangles - 1 : 0);
}

// 무리 group에서 삼각형 하나다(UE
// RandomUniformTriangle(SectionInfos)·RandomTriangle(SectionInfos)). 무리가 비면 0이다(UE는 빈
// 배열을 읽는다 — 정의되지 않은 동작, PUD350).
int32 RandomGroupTriangle(const StaticMeshPortInstanceData& state, const Group& group,
                          PlumePortRandom& random) noexcept {
    const int32 count = static_cast<int32>(group.end - group.begin);
    if (count <= 0) {
        return 0;
    }

    const float slot = random.Rand();
    const int32 picked = ClampIndex(static_cast<int32>(slot * static_cast<float>(count)), count);
    if (state.areaWeighted && state.renderLod != nullptr) {
        const StaticMeshPortSectionInfo& candidate =
            state.sectionInfos[group.begin + static_cast<usize>(picked)];
        const int32 index = random.Rand() < candidate.probability ? picked : candidate.alias;
        const usize entry = group.begin + static_cast<usize>(ClampIndex(index, count));
        const int32 section = state.filteredAndUnfilteredSections[entry];
        const StaticMeshAreaSampling& sampling = state.renderLod->areaWeightedSampling;
        if (section < 0 || static_cast<usize>(section) >= sampling.sectionTriangles.Size() ||
            sampling.sectionTriangles[static_cast<usize>(section)].probabilities.IsEmpty()) {
            return 0;
        }

        const int32 triangle =
            PickTable(random, sampling.sectionTriangles[static_cast<usize>(section)]);
        return state.sectionInfos[entry].firstTriangle + triangle;
    }

    const StaticMeshPortSectionInfo& info =
        state.sectionInfos[group.begin + static_cast<usize>(picked)];
    return info.firstTriangle +
           static_cast<int32>(random.Rand() * static_cast<float>(info.triangleCount));
}

void SetTriangleSample(const PlumeVmExternalContext& context, int32 row, int32 triangle,
                       const Vec3& bary) noexcept {
    context.SetOutputInt(0, row, triangle);
    SetVec3(context, 1, row, bary);
}

// 옛 Coord 출력(BaryCoord xyz, Tri)이다.
void SetCoord(const PlumeVmExternalContext& context, int32 row, int32 triangle,
              const Vec3& bary) noexcept {
    SetVec3(context, 0, row, bary);
    context.SetOutputInt(3, row, triangle);
}

ErrorCode IsValidGroupRows(const PlumeVmExternalContext& context, int32 count) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 value = context.InputInt(0, row);
        SetBool(context, 0, row, value >= 0 && value < count);
    }

    return ErrorCode::None;
}

ErrorCode RandomGroupRows(const PlumeVmExternalContext& context, bool filtered) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const Group group = filtered ? FilteredGroup(state) : UnfilteredGroup(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        const int32 triangle = RandomGroupTriangle(state, group, random);
        SetTriangleSample(context, row, triangle, random.RandomBarycentricCoord());
    }

    return ErrorCode::None;
}

// UE SectionTriangleToTriangle(무리 안 차례 → 삼각형 번호). 최대 ≥ 0이면 clamp 뒤 찾는다(UE는
// 최대 > 0 — 삼각형 하나인 무리가 0을 낸다, 고침 PUD349).
ErrorCode GroupTriangleAtRows(const PlumeVmExternalContext& context, bool filtered) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const Group group = filtered ? FilteredGroup(state) : UnfilteredGroup(state);
    const int32 maximum = group.triangles - 1;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 triangle = 0;
        if (maximum >= 0) {
            const int32 order = ClampIndex(context.InputInt(0, row), maximum + 1);
            int32 accumulated = 0;
            for (usize entry = group.begin; entry < group.end; ++entry) {
                const StaticMeshPortSectionInfo& info = state.sectionInfos[entry];
                if (order < accumulated + info.triangleCount) {
                    triangle = info.firstTriangle + (order - accumulated);
                    break;
                }

                accumulated += info.triangleCount;
            }
        }

        context.SetOutputInt(0, row, triangle);
    }

    return ErrorCode::None;
}

// UE VMGetTriangle·VMGetTriangleInterpolated다. 기저는 세 정점 X·Y·Z를 섞은 뒤 단위 벡터
// 변환(역전치 — 고침 PUD349)이다.
ErrorCode TriangleRows(const PlumeVmExternalContext& context, Space space,
                       bool interpolated) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    const int32 triangles = TriangleCount(state);
    if (triangles > 0 && PositionCount(state) > 0 && TangentCount(state) > 0) {
        const float invDt = InvDeltaSeconds(state);
        const StaticMeshLodVertices& lod = *state.lod;
        for (int32 row = 0; row < context.RowCount(); ++row) {
            const int32 triangle = ClampIndex(context.InputInt(TriangleInput, row), triangles);
            const Vec3 bary = InputVec3(context, BaryInput, row);
            const Corners corners = TriangleCorners(lod, triangle);
            const Basis a = VertexBasis(lod, corners.index0);
            const Basis b = VertexBasis(lod, corners.index1);
            const Basis c = VertexBasis(lod, corners.index2);
            const Vec3 local =
                Barycentric(lod.Position(corners.index0), lod.Position(corners.index1),
                            lod.Position(corners.index2), bary);
            const Vec3 tangent = Barycentric(a.x, b.x, c.x, bary);
            const Vec3 bitangent = Barycentric(a.y, b.y, c.y, bary);
            const Vec3 normal = Barycentric(a.z, b.z, c.z, bary);
            const Vec3 position = handler.Position(local);
            const Vec3 previous = handler.Position(local, true);
            Surface surface;
            surface.velocity = (position - previous) * invDt;
            surface.tangent = handler.UnitVector(tangent);
            surface.bitangent = handler.UnitVector(bitangent);
            surface.normal = handler.UnitVector(normal);
            surface.position = position;
            if (interpolated) {
                const float interp = context.InputFloat(AfterBaryInput, row);
                surface.position = Lerp(previous, position, interp);
                surface.tangent = Lerp(handler.UnitVector(tangent, true), surface.tangent, interp);
                surface.bitangent =
                    Lerp(handler.UnitVector(bitangent, true), surface.bitangent, interp);
                surface.normal = Lerp(handler.UnitVector(normal, true), surface.normal, interp);
            }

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

LinearColor TriangleColor(const StaticMeshPortInstanceData& state, int32 triangle,
                          const Vec3& bary) noexcept {
    const int32 triangles = TriangleCount(state);
    if (triangles <= 0 || ColorCount(state) <= 0) {
        return LinearColor(1.0f, 1.0f, 1.0f, 1.0f);
    }

    const StaticMeshLodVertices& lod = *state.lod;
    const Corners corners = TriangleCorners(lod, ClampIndex(triangle, triangles));
    LinearColor color = LinearColor::FromSRGB(lod.VertexColor(corners.index0)) * bary.x;
    color = color + LinearColor::FromSRGB(lod.VertexColor(corners.index1)) * bary.y;
    color = color + LinearColor::FromSRGB(lod.VertexColor(corners.index2)) * bary.z;
    return color;
}

Vec2 TriangleUv(const StaticMeshPortInstanceData& state, int32 triangle, const Vec3& bary,
                int32 uvSet) noexcept {
    const int32 triangles = TriangleCount(state);
    const int32 channels = UvChannelCount(state);
    if (triangles <= 0 || channels <= 0) {
        return Vec2::Zero();
    }

    const StaticMeshLodVertices& lod = *state.lod;
    const Corners corners = TriangleCorners(lod, ClampIndex(triangle, triangles));
    const uint32 set = static_cast<uint32>(ClampIndex(uvSet, channels));
    Vec2 uv = lod.TexCoord(set, corners.index0) * bary.x;
    uv = uv + lod.TexCoord(set, corners.index1) * bary.y;
    uv = uv + lod.TexCoord(set, corners.index2) * bary.z;
    return uv;
}

// 옛 GetTriPosition(·WS)·GetTriPositionAndVelocityWS: Coord 입력.
ErrorCode DeprecatedTriPositionRows(const PlumeVmExternalContext& context, Space space,
                                    bool velocity) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    const int32 triangles = TriangleCount(state);
    const bool readable = triangles > 0 && PositionCount(state) > 0;
    const float invDt = InvDeltaSeconds(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Vec3 local = Vec3::Zero();
        if (readable) {
            const StaticMeshLodVertices& lod = *state.lod;
            const Corners corners = TriangleCorners(
                lod, ClampIndex(context.InputInt(CoordTriangleInput, row), triangles));
            local =
                Barycentric(lod.Position(corners.index0), lod.Position(corners.index1),
                            lod.Position(corners.index2), InputVec3(context, CoordBaryInput, row));
        }

        const Vec3 position = handler.Position(local);
        SetVec3(context, 0, row, position);
        if (velocity) {
            const Vec3 moved =
                readable ? (position - handler.Position(local, true)) * invDt : Vec3::Zero();
            SetVec3(context, 3, row, moved);
        }
    }

    return ErrorCode::None;
}

// 옛 GetTriTangents(·WS)·GetTriNormal(·WS): 삼각형 기저(접선이 없으면 단위축 변환). 삼각형이 없으면
// 단위축이다(UE는 접선만 보고 빈 index를 읽는다 — 정의되지 않은 동작, PUD350).
ErrorCode DeprecatedTriBasisRows(const PlumeVmExternalContext& context, Space space,
                                 bool normalOnly) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const Handler handler{&state, space};
    const int32 triangles = TriangleCount(state);
    const bool readable = triangles > 0 && TangentCount(state) > 0;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Basis axes{Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f)};
        if (readable) {
            const StaticMeshLodVertices& lod = *state.lod;
            const Vec3 bary = InputVec3(context, CoordBaryInput, row);
            const Corners corners = TriangleCorners(
                lod, ClampIndex(context.InputInt(CoordTriangleInput, row), triangles));
            const Basis a = VertexBasis(lod, corners.index0);
            const Basis b = VertexBasis(lod, corners.index1);
            const Basis c = VertexBasis(lod, corners.index2);
            axes = Basis{Barycentric(a.x, b.x, c.x, bary), Barycentric(a.y, b.y, c.y, bary),
                         Barycentric(a.z, b.z, c.z, bary)};
        }

        const Vec3 normal = handler.UnitVector(axes.z);
        if (normalOnly) {
            SetVec3(context, 0, row, normal);
            continue;
        }

        SetVec3(context, 0, row, handler.UnitVector(axes.x));
        SetVec3(context, 3, row, handler.UnitVector(axes.y));
        SetVec3(context, 6, row, normal);
    }

    return ErrorCode::None;
}

} // namespace

ErrorCode IsValidTriangleRows(const PlumeVmExternalContext& context) noexcept {
    return IsValidGroupRows(context, TriangleCount(StateOf(context)));
}

ErrorCode RandomTriangleRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        const int32 triangle = RandomMeshTriangle(state, random);
        SetTriangleSample(context, row, triangle, random.RandomBarycentricCoord());
    }

    return ErrorCode::None;
}

ErrorCode GetTriangleCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, TriangleCount(StateOf(context)));
}

ErrorCode IsValidFilteredTriangleRows(const PlumeVmExternalContext& context) noexcept {
    return IsValidGroupRows(context, StateOf(context).filteredTriangleCount);
}

ErrorCode RandomFilteredTriangleRows(const PlumeVmExternalContext& context) noexcept {
    return RandomGroupRows(context, true);
}

ErrorCode GetFilteredTriangleCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, StateOf(context).filteredTriangleCount);
}

ErrorCode GetFilteredTriangleAtRows(const PlumeVmExternalContext& context) noexcept {
    return GroupTriangleAtRows(context, true);
}

ErrorCode IsValidUnfilteredTriangleRows(const PlumeVmExternalContext& context) noexcept {
    return IsValidGroupRows(context, StateOf(context).unfilteredTriangleCount);
}

ErrorCode RandomUnfilteredTriangleRows(const PlumeVmExternalContext& context) noexcept {
    return RandomGroupRows(context, false);
}

ErrorCode GetUnfilteredTriangleCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, StateOf(context).unfilteredTriangleCount);
}

ErrorCode GetUnfilteredTriangleAtRows(const PlumeVmExternalContext& context) noexcept {
    return GroupTriangleAtRows(context, false);
}

ErrorCode GetTriangleRows(const PlumeVmExternalContext& context) noexcept {
    return TriangleRows(context, Space::Local, false);
}

ErrorCode GetTriangleWSRows(const PlumeVmExternalContext& context) noexcept {
    return TriangleRows(context, Space::World, false);
}

ErrorCode GetTriangleWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept {
    return TriangleRows(context, Space::World, true);
}

ErrorCode GetTriangleColorRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetColor(context, 0, row,
                 TriangleColor(state, context.InputInt(TriangleInput, row),
                               InputVec3(context, BaryInput, row)));
    }

    return ErrorCode::None;
}

ErrorCode GetTriangleUVRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetVec2(context, 0, row,
                TriangleUv(state, context.InputInt(TriangleInput, row),
                           InputVec3(context, BaryInput, row),
                           context.InputInt(AfterBaryInput, row)));
    }

    return ErrorCode::None;
}

ErrorCode GetTriangleIndicesRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const int32 triangles = TriangleCount(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Corners corners;
        if (triangles > 0) {
            corners = TriangleCorners(*state.lod, ClampIndex(context.InputInt(0, row), triangles));
        }

        context.SetOutputInt(0, row, static_cast<int32>(corners.index0));
        context.SetOutputInt(1, row, static_cast<int32>(corners.index1));
        context.SetOutputInt(2, row, static_cast<int32>(corners.index2));
    }

    return ErrorCode::None;
}

ErrorCode DeprecatedGetTriColorRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetColor(context, 0, row,
                 TriangleColor(state, context.InputInt(CoordTriangleInput, row),
                               InputVec3(context, CoordBaryInput, row)));
    }

    return ErrorCode::None;
}

ErrorCode DeprecatedGetTriUVRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetVec2(context, 0, row,
                TriangleUv(state, context.InputInt(CoordTriangleInput, row),
                           InputVec3(context, CoordBaryInput, row),
                           context.InputInt(CoordTriangleInput + 1, row)));
    }

    return ErrorCode::None;
}

// 옛 RandomTriCoord: RandomTriangle과 같고 난수는 행 난수다(UE FNDIRandomHelperFromStream).
ErrorCode DeprecatedRandomTriCoordRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        PlumePortRandom random(context, row, PlumePortRandInfo{0, 0, -1});
        const int32 triangle = RandomMeshTriangle(state, random);
        SetCoord(context, row, triangle, random.RandomBarycentricCoord());
    }

    return ErrorCode::None;
}

// 옛 RandomTriCoordOnSection: RandomSectionTriangle과 같고 행 난수다. 입력은 Section 하나다.
ErrorCode DeprecatedRandomTriCoordOnSectionRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const int32 sections = SectionCount(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        PlumePortRandom random(context, row, PlumePortRandInfo{0, 0, -1});
        int32 triangle = 0;
        if (sections > 0) {
            const int32 section = ClampIndex(context.InputInt(0, row), sections);
            if (state.areaWeighted) {
                triangle = PickSectionTriangle(random, *state.renderLod, section);
            } else {
                const MeshRenderSection& value =
                    state.renderLod->sections[static_cast<usize>(section)];
                triangle =
                    static_cast<int32>(value.firstIndex / 3) +
                    static_cast<int32>(random.Rand() * static_cast<float>(value.triangleCount));
            }
        }

        SetCoord(context, row, triangle, random.RandomBarycentricCoord());
    }

    return ErrorCode::None;
}

ErrorCode DeprecatedGetTriPositionRows(const PlumeVmExternalContext& context) noexcept {
    return DeprecatedTriPositionRows(context, Space::Local, false);
}

ErrorCode DeprecatedGetTriPositionWSRows(const PlumeVmExternalContext& context) noexcept {
    return DeprecatedTriPositionRows(context, Space::World, false);
}

ErrorCode
DeprecatedGetTriPositionAndVelocityWSRows(const PlumeVmExternalContext& context) noexcept {
    return DeprecatedTriPositionRows(context, Space::World, true);
}

ErrorCode DeprecatedGetTriTangentsRows(const PlumeVmExternalContext& context) noexcept {
    return DeprecatedTriBasisRows(context, Space::Local, false);
}

ErrorCode DeprecatedGetTriTangentsWSRows(const PlumeVmExternalContext& context) noexcept {
    return DeprecatedTriBasisRows(context, Space::World, false);
}

ErrorCode DeprecatedGetTriNormalRows(const PlumeVmExternalContext& context) noexcept {
    return DeprecatedTriBasisRows(context, Space::Local, true);
}

ErrorCode DeprecatedGetTriNormalWSRows(const PlumeVmExternalContext& context) noexcept {
    return DeprecatedTriBasisRows(context, Space::World, true);
}

} // namespace rocks::static_mesh_port_vm
