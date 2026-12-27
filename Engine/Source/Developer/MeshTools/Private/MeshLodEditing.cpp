#include "MeshSectionEntries.h"
#include "StaticMeshLodInputs.h"

#include <MeshTools/MeshLodEditing.h>
#include <MeshTools/StaticMeshCook.h>

#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>

// 메시 LOD 설정 편집이다(Docs/Design/MeshEditor 9·18장).
namespace rocks {

namespace {

// LOD 0의 기본 화면 크기와, 겹친 뒤 LOD를 떼어 놓는 간격이다(UE StaticMeshEditorTools.cpp
// ApplyChanges).
constexpr float FirstLodScreenSize = 1.0f;
constexpr float ScreenSizeStep = 0.01f;

// value를 target에 쓴다(다르면 참).
bool AssignScreenSize(float& target, float value) noexcept {
    if (target == value) {
        return false;
    }

    target = value;
    return true;
}

// lod가 직접 만든 LOD인지다(UE SetNumSourceModels): 원본이 있고, 줄인다면 자기 원본을 줄인다.
bool IsAuthoredLod(const StaticMesh& mesh, usize lod) noexcept {
    const StaticMeshSourceLod& source = mesh.sourceLods[lod];
    return source.hasSource && (!IsStaticMeshLodGenerated(source) ||
                                source.reduction.baseLod == static_cast<int32>(lod));
}

// lod 앞에서 가장 가까운 직접 만든 LOD다(없으면 0).
int32 PreviousAuthoredLod(const StaticMesh& mesh, usize lod) noexcept {
    for (usize previous = lod; previous-- > 1;) {
        if (IsAuthoredLod(mesh, previous)) {
            return static_cast<int32>(previous);
        }
    }

    return 0;
}

// 편집기가 여는 축소 설정이 다른지다(18.3절의 행). 화면에 없는 필드는 쿠킹 결과의 모양을 바꾸지
// 않는다.
bool ReducesDifferently(const MeshReductionSettings& left,
                        const MeshReductionSettings& right) noexcept {
    return left.terminationCriterion != right.terminationCriterion ||
           left.percentTriangles != right.percentTriangles ||
           left.maxTriangles != right.maxTriangles ||
           left.percentVertices != right.percentVertices || left.maxVertices != right.maxVertices ||
           left.weldingThreshold != right.weldingThreshold || left.baseLod != right.baseLod;
}

// change가 lod의 baked 원본을 지우는지다.
bool DropsBakedSource(const StaticMeshSourceLod& lod, const StaticMeshLodChange& change) noexcept {
    return lod.hasBakedSource && change.reduction.HasValue() &&
           ReducesDifferently(lod.reduction, change.reduction.Value());
}

// change가 baked 원본을 지울 때 표에 모두 적어야 하는 섹션 수다. 자기 섹션 정보가 일부만 있는 LOD는
// baked를 지운 뒤 기준 LOD의 값을 이어받아, 고쳤던 섹션 값이 사라진다. 자기 정보가 없으면 0이다.
uint32 SectionsToList(const StaticMesh& mesh, const StaticMeshLodChange& change) noexcept {
    const StaticMeshSourceLod& lod = mesh.sourceLods[change.lod];
    if (!DropsBakedSource(lod, change)) {
        return 0;
    }

    for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
        if (entry.lod == static_cast<int32>(change.lod)) {
            return lod.bakedSource.polygonGroupCount;
        }
    }

    return 0;
}

// change를 LOD 하나에 쓴다. 바뀌면 참이다.
bool WriteLodChange(StaticMeshSourceLod& lod, const StaticMeshLodChange& change) noexcept {
    bool changed = false;
    if (change.build.HasValue() && !AreMeshBuildSettingsEqual(lod.build, change.build.Value())) {
        lod.build = change.build.Value();
        changed = true;
    }

    if (!change.reduction.HasValue() ||
        AreMeshReductionSettingsEqual(lod.reduction, change.reduction.Value())) {
        return changed;
    }

    if (DropsBakedSource(lod, change)) {
        lod.hasBakedSource = false;
        lod.bakedSource = MeshSourceData(lod.bakedSource.attributes.GetAllocator());
    }

    lod.reduction = change.reduction.Value();
    return true;
}

// count번 이후 LOD의 섹션 정보를 지운다(표는 LOD 차례다).
bool DropSectionInfoFrom(StaticMesh& mesh, usize count) noexcept {
    usize kept = 0;
    while (kept < mesh.sectionInfo.Size() &&
           mesh.sectionInfo[kept].lod < static_cast<int32>(count)) {
        ++kept;
    }

    if (kept == mesh.sectionInfo.Size()) {
        return false;
    }

    (void)mesh.sectionInfo.TryRemoveAt(kept, mesh.sectionInfo.Size() - kept);
    return true;
}

// 손으로 정하는 기본 화면 크기를 규칙대로 벌린다(9.6절 4). 바뀌면 참이다.
bool SeparateScreenSizes(StaticMesh& mesh) noexcept {
    bool changed = false;
    for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        float& size = mesh.sourceLods[lod].screenSize.defaultValue;
        if (lod == 0) {
            changed = AssignScreenSize(size, FirstLodScreenSize) || changed;
        } else if (size >= mesh.sourceLods[lod - 1].screenSize.defaultValue) {
            const float apart = FirstLodScreenSize - ScreenSizeStep * static_cast<float>(lod);
            changed = AssignScreenSize(size, apart) || changed;
        }
    }

    return changed;
}

// 원본 없는 LOD 하나를 끝에 더한다(UE SetNumSourceModels). 계약: LOD가 하나 이상이다.
Result<void> AddReducedLod(StaticMesh& mesh) noexcept {
    const usize lod = mesh.sourceLods.Size();
    const int32 base = IsAuthoredLod(mesh, lod - 1) ? static_cast<int32>(lod - 1)
                                                    : PreviousAuthoredLod(mesh, lod - 1);
    auto added = mesh.sourceLods.TryEmplaceBack(mesh.sourceLods.GetAllocator());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    StaticMeshSourceLod& made = *added.Value();
    // 모든 LOD가 메시의 라이트맵 좌표 번호를 함께 쓴다(뒤에 원본을 들여올 때의 값).
    made.build.dstLightmapIndex = mesh.lightMapCoordinateIndex;
    made.reduction.baseLod = base;
    float percent = 1.0f;
    for (int32 step = base; step < static_cast<int32>(lod); ++step) {
        percent *= 0.5f;
    }

    made.reduction.percentTriangles = percent;
    if (mesh.autoComputeLodScreenSize) {
        return Result<void>::Success();
    }

    float sizes[StaticMeshMaxLods] = {};
    StaticMeshAutoScreenSizes(Span<float>(sizes, lod + 1));
    const float previous = mesh.sourceLods[lod - 1].screenSize.defaultValue;
    made.screenSize.defaultValue = sizes[lod] < previous ? sizes[lod] : previous * 0.5f;
    return Result<void>::Success();
}

// LOD 하나의 삼각형·정점 수다.
struct LodCounts {
    double triangles = 0.0;
    double vertices = 0.0;
};

LodCounts CountsOf(const MeshSourceData& data) noexcept {
    return LodCounts{static_cast<double>(data.triangleCount),
                     static_cast<double>(data.vertexCount)};
}

// 수 count에 비율과 최대 수를 적용했을 때 남는 몫이다.
double KeptFraction(double count, float percent, uint32 maximum) noexcept {
    const double kept =
        math::Min(count * static_cast<double>(percent), static_cast<double>(maximum));
    return count > 0.0 ? math::Clamp(kept / count, 0.0, 1.0) : 1.0;
}

bool UsesTriangles(const MeshReductionSettings& reduction) noexcept {
    return reduction.terminationCriterion != MeshReductionTermination::Vertices;
}

bool UsesVertices(const MeshReductionSettings& reduction) noexcept {
    return reduction.terminationCriterion != MeshReductionTermination::Triangles;
}

// 쿠킹한 LOD의 수를 어림한다. 줄인 LOD는 기준의 수에 축소 설정을 적용한다.
LodCounts EstimateCounts(const StaticMesh& mesh, uint32 lod) noexcept {
    const StaticMeshSourceLod& source = mesh.sourceLods[lod];
    if (!IsStaticMeshLodGenerated(source)) {
        return CountsOf(source.source);
    }

    if (source.hasBakedSource) {
        return CountsOf(source.bakedSource);
    }

    const uint32 base = mesh_cook::FindReductionBase(mesh, lod);
    if (base == MeshNoIndex) {
        return LodCounts{};
    }

    const LodCounts from = base == lod ? CountsOf(source.source) : EstimateCounts(mesh, base);
    const MeshReductionSettings& reduction = source.reduction;
    double kept = 1.0;
    if (UsesTriangles(reduction)) {
        kept = KeptFraction(from.triangles, reduction.percentTriangles, reduction.maxTriangles);
    }

    if (UsesVertices(reduction)) {
        kept = math::Min(
            kept, KeptFraction(from.vertices, reduction.percentVertices, reduction.maxVertices));
    }

    return LodCounts{from.triangles * kept, from.vertices * kept};
}

// 기준의 수가 before에서 after로 바뀔 때 결과의 수가 남는 비율이다.
float RescalePercent(float percent, double before, double after) noexcept {
    if (before <= 0.0 || after <= 0.0) {
        return percent;
    }

    return static_cast<float>(math::Min(1.0, static_cast<double>(percent) * before / after));
}

// LOD 1부터 줄여 만든 LOD가 있는지다. 있으면 자동 화면 크기가 축소 오차에서 나온다. baked 원본을
// 쓰는 LOD는 오차가 없다.
bool HasReducedLod(const StaticMesh& mesh) noexcept {
    for (usize lod = 1; lod < mesh.sourceLods.Size(); ++lod) {
        const StaticMeshSourceLod& source = mesh.sourceLods[lod];
        if (IsStaticMeshLodGenerated(source) && !source.hasBakedSource) {
            return true;
        }
    }

    return false;
}

} // namespace

bool IsStaticMeshReductionAvailable() noexcept {
    return true;
}

bool IsSkeletalMeshReductionAvailable() noexcept {
    return false;
}

Result<bool> ApplyStaticMeshLodSettings(StaticMesh& mesh,
                                        const StaticMeshLodSettingsEdit& edit) noexcept {
    const usize before = mesh.sourceLods.Size();
    for (const StaticMeshLodChange& change : edit.changes) {
        if (change.lod >= before) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize after = edit.lodCount.HasValue() ? edit.lodCount.Value() : before;
    if (after != before && (before == 0 || after == 0 || after > StaticMeshMaxLods)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = mesh.sourceLods.TryReserve(after); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    // 메시를 고치기 전에 자리를 모두 잡는다.
    usize listed = mesh.sectionInfo.Size();
    for (const StaticMeshLodChange& change : edit.changes) {
        listed += SectionsToList(mesh, change);
    }

    if (auto reserved = mesh.sectionInfo.TryReserve(listed); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (const StaticMeshLodChange& change : edit.changes) {
        if (auto kept = mesh_sections::ListAllSections(mesh.sectionInfo, change.lod, change.lod,
                                                       SectionsToList(mesh, change));
            !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    bool changed = after != before;
    for (const StaticMeshLodChange& change : edit.changes) {
        changed = WriteLodChange(mesh.sourceLods[change.lod], change) || changed;
    }

    if (after < before) {
        (void)mesh.sourceLods.TryRemoveAt(after, before - after);
    }

    if (after != before) {
        // 늘릴 때도 없는 LOD를 가리키던 항목이 새 LOD에 붙지 않게 한다.
        (void)DropSectionInfoFrom(mesh, math::Min(before, after));
    }

    // 늘린 LOD의 값이 앞 LOD의 맞춘 값을 본다.
    const bool manual = !mesh.autoComputeLodScreenSize;
    changed = (manual && SeparateScreenSizes(mesh)) || changed;
    while (mesh.sourceLods.Size() < after) {
        if (auto added = AddReducedLod(mesh); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    changed = (manual && SeparateScreenSizes(mesh)) || changed;
    return Result<bool>::Success(changed);
}

Result<bool> SetStaticMeshAutoScreenSize(StaticMesh& mesh, bool automatic,
                                         Span<const float> builtSizes) noexcept {
    if (mesh.autoComputeLodScreenSize == automatic) {
        return Result<bool>::Success(false);
    }

    if (automatic) {
        mesh.autoComputeLodScreenSize = true;
        return Result<bool>::Success(true);
    }

    const bool built = builtSizes.Size() == mesh.sourceLods.Size();
    if (!built && HasReducedLod(mesh)) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    // 상한을 넘는 LOD는 쿠킹이 거절한다. 그 값은 그대로 둔다.
    float sizes[StaticMeshMaxLods] = {};
    const usize count = math::Min(mesh.sourceLods.Size(), usize{StaticMeshMaxLods});
    StaticMeshAutoScreenSizes(Span<float>(sizes, count));
    for (usize lod = 0; lod < count; ++lod) {
        const float size = built ? builtSizes[lod] : sizes[lod];
        mesh.sourceLods[lod].screenSize.defaultValue = lod == 0 ? FirstLodScreenSize : size;
    }

    mesh.autoComputeLodScreenSize = false;
    return Result<bool>::Success(true);
}

Result<void> RemoveStaticMeshLod(StaticMesh& mesh, uint32 lod) noexcept {
    if (lod == 0 || lod >= mesh.sourceLods.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const LodCounts lost = EstimateCounts(mesh, lod);
    if (auto removed = mesh.sourceLods.TryRemoveAt(lod); !removed) {
        return removed;
    }

    // 표는 (LOD, 섹션) 차례다. 지운 LOD의 항목을 빼고 뒤를 당겨도 차례가 남는다.
    const int32 gone = static_cast<int32>(lod);
    usize kept = 0;
    for (usize index = 0; index < mesh.sectionInfo.Size(); ++index) {
        MeshSectionInfoEntry entry = mesh.sectionInfo[index];
        if (entry.lod == gone) {
            continue;
        }

        entry.lod -= entry.lod > gone ? 1 : 0;
        mesh.sectionInfo[kept++] = entry;
    }

    if (kept < mesh.sectionInfo.Size()) {
        (void)mesh.sectionInfo.TryRemoveAt(kept, mesh.sectionInfo.Size() - kept);
    }

    // 앞 LOD부터 고쳐야 직접 만든 LOD 판정이 새 번호로 맞는다.
    for (usize index = lod; index < mesh.sourceLods.Size(); ++index) {
        StaticMeshSourceLod& later = mesh.sourceLods[index];
        MeshReductionSettings& reduction = later.reduction;
        int32& base = reduction.baseLod;
        const bool rebased = base == gone;
        if (base > gone) {
            --base;
        } else if (rebased) {
            base = PreviousAuthoredLod(mesh, index);
        }

        base = math::Clamp(base, 0, static_cast<int32>(index));
        if (!rebased || !IsStaticMeshLodGenerated(later)) {
            continue;
        }

        const LodCounts next = EstimateCounts(mesh, static_cast<uint32>(base));
        if (UsesTriangles(reduction)) {
            reduction.percentTriangles =
                RescalePercent(reduction.percentTriangles, lost.triangles, next.triangles);
        }

        if (UsesVertices(reduction)) {
            reduction.percentVertices =
                RescalePercent(reduction.percentVertices, lost.vertices, next.vertices);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
