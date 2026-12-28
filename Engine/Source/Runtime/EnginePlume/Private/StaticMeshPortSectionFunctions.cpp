#include "PlumePortRandom.h"
#include "StaticMeshPortFunctionShared.h"
#include "StaticMeshPortRowFunctions.h"
#include "StaticMeshPortTransforms.h"

#include <Core/Math/WeightedAliasTable.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>

// StaticMesh 포트 섹션·기타
// 함수다(Docs/Design/Plume/09-DataPorts/09.20.7-Pu8g3StaticMeshFunctions.ko.md 섹션·기타 — UE
// VMIsValidSection·VMRandomSection 꼴·VMGetPreSkinnedLocalBounds·VMGetMeshBounds·
// VMGetLocalToWorld·VMSetInstanceIndex).
namespace rocks::static_mesh_port_vm {

namespace {

constexpr uint32 MatrixElements = 16;

// 섹션 section의 삼각형 수다(범위 밖이면 0).
int32 SectionTriangles(const StaticMeshPortInstanceData& state, int32 section) noexcept {
    if (section < 0 || section >= SectionCount(state)) {
        return 0;
    }

    return static_cast<int32>(state.renderLod->sections[static_cast<usize>(section)].triangleCount);
}

int32 SectionFirstTriangle(const StaticMeshPortInstanceData& state, int32 section) noexcept {
    return static_cast<int32>(state.renderLod->sections[static_cast<usize>(section)].firstIndex /
                              3);
}

int32 GroupBegin(const StaticMeshPortInstanceData& state, bool filtered) noexcept {
    return filtered ? 0 : state.filteredSectionCount;
}

int32 GroupCount(const StaticMeshPortInstanceData& state, bool filtered) noexcept {
    return filtered ? state.filteredSectionCount
                    : static_cast<int32>(state.filteredAndUnfilteredSections.Size()) -
                          state.filteredSectionCount;
}

// 무리에서 섹션 하나다(목록이 비면 0). 면적 가중이면 무리 섹션 alias로 고른 차례 k의 목록[k]다(UE는
// 목록을 한 번 더 찾는다 — 고침, PUD349).
int32 RandomGroupSection(const StaticMeshPortInstanceData& state, bool filtered,
                         PlumePortRandom& random) noexcept {
    const int32 count = GroupCount(state, filtered);
    if (count <= 0) {
        return 0;
    }

    const usize begin = static_cast<usize>(GroupBegin(state, filtered));
    if (state.areaWeighted) {
        const int32 picked =
            ClampIndex(static_cast<int32>(random.Rand() * static_cast<float>(count)), count);
        const StaticMeshPortSectionInfo& info =
            state.sectionInfos[begin + static_cast<usize>(picked)];
        const int32 index = random.Rand() < info.probability ? picked : info.alias;
        return state
            .filteredAndUnfilteredSections[begin + static_cast<usize>(ClampIndex(index, count))];
    }

    return state
        .filteredAndUnfilteredSections[begin + static_cast<usize>(random.RandRange(0, count - 1))];
}

ErrorCode SectionAtRows(const PlumeVmExternalContext& context, bool filtered) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const int32 count = GroupCount(state, filtered);
    const usize begin = static_cast<usize>(GroupBegin(state, filtered));
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 section = 0;
        if (count > 0) {
            section =
                state.filteredAndUnfilteredSections[begin + static_cast<usize>(ClampIndex(
                                                                context.InputInt(0, row), count))];
        }

        context.SetOutputInt(0, row, section);
    }

    return ErrorCode::None;
}

ErrorCode RandomGroupSectionRows(const PlumeVmExternalContext& context, bool filtered,
                                 bool rowRandom) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const PlumePortRandInfo info =
            rowRandom ? PlumePortRandInfo{0, 0, -1} : PlumePortRandom::ReadInfo(context, 0, row);
        PlumePortRandom random(context, row, info);
        context.SetOutputInt(0, row, RandomGroupSection(state, filtered, random));
    }

    return ErrorCode::None;
}

// bounds 다섯(Center·ExtentsMin·ExtentsMax·Extents·Half Extents)이다.
void SetBounds(const PlumeVmExternalContext& context, int32 row, const Vec3& center,
               const Vec3& half) noexcept {
    SetVec3(context, 0, row, center);
    SetVec3(context, 3, row, center - half);
    SetVec3(context, 6, row, center + half);
    SetVec3(context, 9, row, half * 2.0f);
    SetVec3(context, 12, row, half);
}

ErrorCode MatrixRows(const PlumeVmExternalContext& context, const Mat4& matrix) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        for (uint32 element = 0; element < MatrixElements; ++element) {
            context.SetOutputFloat(element, row, matrix.m[element]);
        }
    }

    return ErrorCode::None;
}

} // namespace

ErrorCode IsValidSectionRows(const PlumeVmExternalContext& context) noexcept {
    const int32 sections = SectionCount(StateOf(context));
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 section = context.InputInt(0, row);
        SetBool(context, 0, row, section >= 0 && section < sections);
    }

    return ErrorCode::None;
}

ErrorCode GetSectionTriangleCountRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, SectionTriangles(state, context.InputInt(0, row)));
    }

    return ErrorCode::None;
}

// 입력은 RandomInfo(0–2)·Section(3)이다. LOD가 없으면 0과 무게중심이다(UE는 null LOD를 읽는다 —
// 정의되지 않은 동작, PUD350).
ErrorCode RandomSectionTriangleRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const int32 sections = SectionCount(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        int32 triangle = 0;
        if (sections > 0) {
            const int32 section = ClampIndex(context.InputInt(3, row), sections);
            if (state.areaWeighted) {
                const StaticMeshAreaSampling& sampling = state.renderLod->areaWeightedSampling;
                const MeshAliasTableData& table =
                    sampling.sectionTriangles[static_cast<usize>(section)];
                if (!table.probabilities.IsEmpty()) {
                    const float r1 = random.Rand();
                    const float r0 = random.Rand();
                    triangle = SectionFirstTriangle(state, section) +
                               math::PickWeightedAlias(table.probabilities.View(),
                                                       table.aliases.View(), r0, r1);
                }
            } else {
                triangle = SectionFirstTriangle(state, section) +
                           static_cast<int32>(random.Rand() *
                                              static_cast<float>(SectionTriangles(state, section)));
            }
        }

        context.SetOutputInt(0, row, triangle);
        SetVec3(context, 1, row, random.RandomBarycentricCoord());
    }

    return ErrorCode::None;
}

// 입력은 Section·Index다. 삼각형이 없는 섹션은 0이다(UE는 Clamp(i, 0, −1)로 앞 섹션 삼각형을
// 낸다 — 고침, PUD349).
ErrorCode GetSectionTriangleAtRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 section = context.InputInt(0, row);
        const int32 triangles = SectionTriangles(state, section);
        int32 triangle = 0;
        if (triangles > 0) {
            triangle = ClampIndex(context.InputInt(1, row), triangles) +
                       SectionFirstTriangle(state, section);
        }

        context.SetOutputInt(0, row, triangle);
    }

    return ErrorCode::None;
}

ErrorCode GetFilteredSectionAtRows(const PlumeVmExternalContext& context) noexcept {
    return SectionAtRows(context, true);
}

ErrorCode GetUnfilteredSectionAtRows(const PlumeVmExternalContext& context) noexcept {
    return SectionAtRows(context, false);
}

ErrorCode GetSectionCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, SectionCount(StateOf(context)));
}

ErrorCode GetFilteredSectionCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, GroupCount(StateOf(context), true));
}

ErrorCode GetUnfilteredSectionCountRows(const PlumeVmExternalContext& context) noexcept {
    return CountRows(context, GroupCount(StateOf(context), false));
}

ErrorCode RandomSectionRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const int32 sections = SectionCount(state);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        PlumePortRandom random(context, row, PlumePortRandom::ReadInfo(context, 0, row));
        int32 section = 0;
        if (state.areaWeighted) {
            const MeshAliasTableData& table = state.renderLod->areaWeightedSampling.sections;
            const float r1 = random.Rand();
            const float r0 = random.Rand();
            section =
                math::PickWeightedAlias(table.probabilities.View(), table.aliases.View(), r0, r1);
        } else {
            section = random.RandRange(0, sections - 1 > 0 ? sections - 1 : 0);
        }

        context.SetOutputInt(0, row, section);
    }

    return ErrorCode::None;
}

ErrorCode RandomFilteredSectionRows(const PlumeVmExternalContext& context) noexcept {
    return RandomGroupSectionRows(context, true, false);
}

ErrorCode RandomUnfilteredSectionRows(const PlumeVmExternalContext& context) noexcept {
    return RandomGroupSectionRows(context, false, false);
}

ErrorCode DeprecatedRandomSectionRows(const PlumeVmExternalContext& context) noexcept {
    return RandomGroupSectionRows(context, true, true);
}

ErrorCode IsValidRows(const PlumeVmExternalContext& context) noexcept {
    const bool valid = StateOf(context).meshValid;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetBool(context, 0, row, valid);
    }

    return ErrorCode::None;
}

ErrorCode GetPreSkinnedLocalBoundsRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetBounds(context, row, state.boundsCenter, state.boundsHalfExtent);
    }

    return ErrorCode::None;
}

ErrorCode GetMeshBoundsRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetBounds(context, row, state.boundsCenter, state.boundsHalfExtent);
        SetVec3(context, 15, row, state.ownerToMeshVector);
    }

    return ErrorCode::None;
}

// UE FBox::TransformBy(FMatrix): 중심은 점 변환, 반 크기 e'ᵢ = Σⱼ |eⱼ·Mⱼᵢ|다.
ErrorCode GetMeshBoundsWSRows(const PlumeVmExternalContext& context) noexcept {
    const StaticMeshPortInstanceData& state = StateOf(context);
    const Mat4& matrix = state.transform;
    const Vec3 center = matrix.TransformPoint(state.boundsCenter);
    const Vec3& e = state.boundsHalfExtent;
    const Vec3 half(math::Abs(e.x * matrix.At(0, 0)) + math::Abs(e.y * matrix.At(1, 0)) +
                        math::Abs(e.z * matrix.At(2, 0)),
                    math::Abs(e.x * matrix.At(0, 1)) + math::Abs(e.y * matrix.At(1, 1)) +
                        math::Abs(e.z * matrix.At(2, 1)),
                    math::Abs(e.x * matrix.At(0, 2)) + math::Abs(e.y * matrix.At(1, 2)) +
                        math::Abs(e.z * matrix.At(2, 2)));
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetBounds(context, row, center, half);
        SetVec3(context, 15, row, state.ownerToMeshVector);
    }

    return ErrorCode::None;
}

ErrorCode GetLocalToWorldRows(const PlumeVmExternalContext& context) noexcept {
    return MatrixRows(context, StateOf(context).transform);
}

ErrorCode GetLocalToWorldInverseTransposedRows(const PlumeVmExternalContext& context) noexcept {
    return MatrixRows(context, StateOf(context).transformInverseTransposed);
}

ErrorCode GetWorldVelocityRows(const PlumeVmExternalContext& context) noexcept {
    const Vec3 velocity = StateOf(context).physicsVelocity;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        SetVec3(context, 0, row, velocity);
    }

    return ErrorCode::None;
}

// 행 차례대로 읽어 그때 값과 다르면 바꾸고 표시한다(UE 5044–5054). 표시가 있으면 끝에 변환을 다시
// 채우고 이전 값 넷 = 지금 값이다(9.20.5절 "SetInstanceIndex의 변환"). RequiresSerial이다.
ErrorCode SetInstanceIndexRows(const PlumeVmExternalContext& context) noexcept {
    StaticMeshPortInstanceData& state = MutableStateOf(context);
    bool changed = false;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 index = context.InputInt(0, row);
        if (index != state.instanceIndex) {
            changed = true;
            state.instanceIndex = index;
        }
    }

    if (changed) {
        StaticMeshPortApplyTransforms(state);
        StaticMeshPortKeepPrevious(state);
    }

    return ErrorCode::None;
}

} // namespace rocks::static_mesh_port_vm
