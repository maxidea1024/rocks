#include <MeshTools/SkeletalMeshLodEditing.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>

#include "Import/MeshLodImportSections.h"
#include "MeshLodCounts.h"
#include "MeshSectionEntries.h"
#include "SkeletalMeshLodChoice.h"
#include "SkeletalMeshLodRegroup.h"

// 스킨 메시 LOD 설정 편집이다(Docs/Design/MeshEditor 19.3·19.4절).
namespace rocks {

namespace {

namespace skeletal_mesh_lod_editing {

using namespace mesh_lod_counts;
using Termination = SkeletalMeshReductionTermination;

// 앞 LOD를 처음 줄이는 LOD의 비율이다(UE BaseEngine.ini의 LOD 1).
constexpr float FirstReducedPercent = 0.25f;
constexpr uint32 NoMaximum = NumericLimits<uint32>::Max();

// 편집기가 여는 축소 설정이 다른지다(19.5절의 행). 나머지 필드는 쿠킹 결과를 바꾸지 않는다.
bool ReducesDifferently(const SkeletalMeshReductionSettings& left,
                        const SkeletalMeshReductionSettings& right) noexcept {
    return left.terminationCriterion != right.terminationCriterion ||
           left.percentTriangles != right.percentTriangles ||
           left.percentVertices != right.percentVertices ||
           left.maxTriangles != right.maxTriangles || left.maxVertices != right.maxVertices ||
           left.maxTrianglesFromPercent != right.maxTrianglesFromPercent ||
           left.maxVerticesFromPercent != right.maxVerticesFromPercent ||
           left.remapMorphTargets != right.remapMorphTargets ||
           left.maxBonesPerVertex != right.maxBonesPerVertex ||
           left.enforceBoneBoundaries != right.enforceBoneBoundaries ||
           left.mergeCoincidentVertexBones != right.mergeCoincidentVertexBones ||
           left.lockEdges != right.lockEdges ||
           left.lockColorBoundaries != right.lockColorBoundaries || left.baseLod != right.baseLod;
}

bool UsesTrianglePercent(const SkeletalMeshReductionSettings& reduction) noexcept {
    return reduction.terminationCriterion == Termination::Triangles ||
           reduction.terminationCriterion == Termination::TrianglesOrVertices;
}

bool UsesVertexPercent(const SkeletalMeshReductionSettings& reduction) noexcept {
    return reduction.terminationCriterion == Termination::Vertices ||
           reduction.terminationCriterion == Termination::TrianglesOrVertices;
}

// 축소 설정이 수를 남기는 몫이다. 목표가 둘이면 먼저 닿는 쪽(더 많이 남는 쪽)이다.
double KeptBy(const SkeletalMeshReductionSettings& reduction, const LodCounts& from) noexcept {
    switch (reduction.terminationCriterion) {
    case Termination::Triangles:
        return KeptFraction(from.triangles, reduction.percentTriangles,
                            reduction.maxTrianglesFromPercent);
    case Termination::Vertices:
        return KeptFraction(from.vertices, reduction.percentVertices,
                            reduction.maxVerticesFromPercent);
    case Termination::TrianglesOrVertices:
        return math::Max(KeptFraction(from.triangles, reduction.percentTriangles, NoMaximum),
                         KeptFraction(from.vertices, reduction.percentVertices, NoMaximum));
    case Termination::AbsoluteTriangles:
        return KeptFraction(from.triangles, 1.0f, reduction.maxTriangles);
    case Termination::AbsoluteVertices:
        return KeptFraction(from.vertices, 1.0f, reduction.maxVertices);
    case Termination::AbsoluteTrianglesOrVertices:
        return math::Max(KeptFraction(from.triangles, 1.0f, reduction.maxTriangles),
                         KeptFraction(from.vertices, 1.0f, reduction.maxVertices));
    }

    return 1.0;
}

// 쿠킹한 LOD의 수를 어림한다. 못 만드는 LOD는 0이다.
LodCounts EstimateCounts(const SkeletalMesh& mesh, uint32 lod) noexcept {
    const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
    if (!choice.hasInput) {
        return LodCounts{};
    }

    const LodCounts from = choice.reduceFrom == MeshNoIndex
                               ? CountsOf(*choice.data)
                               : EstimateCounts(mesh, choice.reduceFrom);
    const double kept = choice.reduces ? KeptBy(mesh.sourceLods[lod].reduction, from) : 1.0;
    return LodCounts{from.triangles * kept, from.vertices * kept};
}

// lod가 줄이는 앞 LOD다. baked 원본이 있어도 설정의 기준을 본다. 제 원본을 쓰면 MeshNoIndex다.
uint32 EarlierBase(const SkeletalMesh& mesh, uint32 lod) noexcept {
    const SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    if (lod == 0 || !IsSkeletalMeshLodGenerated(source, static_cast<int32>(lod))) {
        return MeshNoIndex;
    }

    bool replaced = false;
    const uint32 base = SkeletalReductionBase(source, lod, replaced);
    return base < lod ? base : MeshNoIndex;
}

// lod 앞에서 가장 가까운 직접 만든 LOD다(없으면 0).
uint32 PreviousAuthoredLod(const SkeletalMesh& mesh, uint32 lod) noexcept {
    while (lod > 1) {
        --lod;
        if (EarlierBase(mesh, lod) == MeshNoIndex) {
            return lod;
        }
    }

    return 0;
}

void DropBakedSource(SkeletalMeshSourceLod& lod) noexcept {
    lod.hasBakedSource = false;
    lod.bakedSource = MeshSourceData(lod.bakedSource.attributes.GetAllocator());
}

// 축소로 만드는 LOD 하나를 끝에 더한다(UE AddSourceModel·CopyAutogeneratedLODInfoFromPreviousLOD).
// 섹션 번호로 적은 값은 부르는 쪽이 준다(CopySectionValues). 계약: LOD가 하나 이상이고 자리를
// 잡았다.
Result<void> AddReducedLod(SkeletalMesh& mesh) noexcept {
    const auto lod = static_cast<uint32>(mesh.sourceLods.Size());
    const SkeletalMeshSourceLod& previous = mesh.sourceLods[lod - 1];
    const uint32 base = EarlierBase(mesh, lod - 1);
    SkeletalMeshSourceLod made(mesh.sourceLods.GetAllocator());
    if (base != MeshNoIndex) {
        made.reduction = previous.reduction;
        made.reduction.baseLod = static_cast<int32>(base);
        made.reduction.percentTriangles *= 0.5f;
        made.reduction.percentVertices *= 0.5f;
    } else {
        made.reduction.baseLod = static_cast<int32>(lod) - 1;
        made.reduction.percentTriangles = FirstReducedPercent;
        made.reduction.percentVertices = FirstReducedPercent;
    }

    made.screenSize.defaultValue =
        previous.screenSize.defaultValue * mesh_import::AddedLodScreenSizeScale;
    made.lodHysteresis = previous.lodHysteresis;
    made.weightOfPrioritization = previous.weightOfPrioritization;
    if (!made.bonesToRemove.TryAppend(previous.bonesToRemove.View()) ||
        !made.bonesToPrioritize.TryAppend(previous.bonesToPrioritize.View()) ||
        !made.bakePose.TryAssign(previous.bakePose) ||
        !made.bakePoseOverride.TryAssign(previous.bakePoseOverride)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        if (auto grown = mesh.clothing[index].lodMap.TryPushBack(ClothNoLod); !grown) {
            return grown;
        }
    }

    return mesh.sourceLods.TryPushBack(Move(made));
}

// 원본 LOD lod부터 count개를 천의 lodMap과 함께 지운다. 섹션 정보는 부르는 쪽이 고친다.
void EraseLods(SkeletalMesh& mesh, uint32 lod, usize count) noexcept {
    (void)mesh.sourceLods.TryRemoveAt(lod, count);
    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        Array<int32>& map = mesh.clothing[index].lodMap;
        if (lod < map.Size()) {
            (void)map.TryRemoveAt(lod, math::Min(count, map.Size() - lod));
        }
    }
}

// 제 원본을 쓰는 LOD lod를 지울 때 원본을 물려받을 LOD다(없으면 MeshNoIndex).
uint32 FindHeir(const SkeletalMesh& mesh, uint32 lod) noexcept {
    const SkeletalLodBuildChoice gone = ChooseSkeletalLodBuild(mesh, lod);
    if (!gone.hasInput || gone.baked || gone.reduceFrom != MeshNoIndex) {
        return MeshNoIndex;
    }

    for (uint32 later = lod + 1; later < mesh.sourceLods.Size(); ++later) {
        if (!mesh.sourceLods[later].hasSource &&
            ChooseSkeletalLodBuild(mesh, later).reduceFrom == lod) {
            return later;
        }
    }

    return MeshNoIndex;
}

// from의 원본과 그 기록을 to로 옮기고, to가 제 원본을 줄이게 한다.
void HandOverSource(SkeletalMesh& mesh, uint32 from, uint32 to) noexcept {
    SkeletalMeshSourceLod& gone = mesh.sourceLods[from];
    SkeletalMeshSourceLod& heir = mesh.sourceLods[to];
    heir.hasSource = true;
    heir.source = Move(gone.source);
    heir.build = gone.build;
    heir.importFile = Move(gone.importFile);
    heir.importedWithBase = gone.importedWithBase;
    heir.morphFiles = Move(gone.morphFiles);
    heir.reduction.baseLod = static_cast<int32>(to);
}

// 절대 수를 전의 결과 made까지 줄인다. 절대 수는 기준보다 클 수 있다(그래서 줄이지 않았다).
void LimitMaximums(SkeletalMeshReductionSettings& reduction, const LodCounts& made) noexcept {
    const Termination criterion = reduction.terminationCriterion;
    const bool both = criterion == Termination::AbsoluteTrianglesOrVertices;
    if ((both || criterion == Termination::AbsoluteTriangles) && made.triangles >= 1.0) {
        reduction.maxTriangles =
            math::Min(reduction.maxTriangles, static_cast<uint32>(made.triangles));
    }

    if ((both || criterion == Termination::AbsoluteVertices) && made.vertices >= 1.0) {
        reduction.maxVertices =
            math::Min(reduction.maxVertices, static_cast<uint32>(made.vertices));
    }
}

// 기준의 수가 before에서 after로 바뀌어도 결과의 수 made가 남게 목표를 고친다.
void RescaleReduction(SkeletalMeshReductionSettings& reduction, const LodCounts& before,
                      const LodCounts& after, const LodCounts& made) noexcept {
    if (UsesTrianglePercent(reduction)) {
        reduction.percentTriangles =
            RescalePercent(reduction.percentTriangles, before.triangles, after.triangles);
    }

    if (UsesVertexPercent(reduction)) {
        reduction.percentVertices =
            RescalePercent(reduction.percentVertices, before.vertices, after.vertices);
    }

    LimitMaximums(reduction, made);
}

// 기준의 수가 base일 때 결과의 수가 wanted가 되게 목표를 고친다.
void AimFor(SkeletalMeshReductionSettings& reduction, const LodCounts& wanted,
            const LodCounts& base) noexcept {
    if (UsesTrianglePercent(reduction)) {
        reduction.percentTriangles = RescalePercent(1.0f, wanted.triangles, base.triangles);
    }

    if (UsesVertexPercent(reduction)) {
        reduction.percentVertices = RescalePercent(1.0f, wanted.vertices, base.vertices);
    }

    LimitMaximums(reduction, wanted);
}

// 새로 고른 축소 기준 base를 LOD lod가 쓸 수 있는지다. 자기 번호는 제 원본이 있을 때만이다.
bool IsBaseUsable(const SkeletalMeshSourceLod& source, uint32 lod, int32 base) noexcept {
    const auto own = static_cast<int32>(lod);
    return base >= 0 && (base < own || (base == own && source.hasSource));
}

// LOD lod를 지울 때 뒤 LOD는 앞 LOD의 화면 크기를 받는다(UE RemoveLOD) — 전환 거리는 자리를
// 따른다.
void PassScreenSizes(SkeletalMesh& mesh, uint32 lod) noexcept {
    PerPlatformFloat size = Move(mesh.sourceLods[lod].screenSize);
    for (usize later = lod + 1; later < mesh.sourceLods.Size(); ++later) {
        PerPlatformFloat own = Move(mesh.sourceLods[later].screenSize);
        mesh.sourceLods[later].screenSize = Move(size);
        size = Move(own);
    }
}

} // namespace skeletal_mesh_lod_editing

} // namespace

Result<bool> ApplySkeletalMeshLodSettings(SkeletalMesh& mesh,
                                          const SkeletalMeshLodSettingsEdit& edit,
                                          Array<LostClothBinding>& lost) noexcept {
    using namespace skeletal_mesh_lod_editing;
    const usize before = mesh.sourceLods.Size();
    const usize after = edit.lodCount.HasValue() ? edit.lodCount.Value() : before;
    if (after != before && (before == 0 || after == 0 || after > SkeletalMeshMaxLods)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    bool changed = after != before;
    for (const SkeletalMeshLodChange& change : edit.changes) {
        if (change.lod >= before) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        // 이미 든 틀린 기준은 쿠킹이 갈음한다. 다른 필드만 고칠 수 있게 둔다.
        const SkeletalMeshSourceLod& lod = mesh.sourceLods[change.lod];
        if (change.reduction.baseLod != lod.reduction.baseLod &&
            !IsBaseUsable(lod, change.lod, change.reduction.baseLod)) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        changed =
            changed || !AreSkeletalMeshReductionSettingsEqual(lod.reduction, change.reduction);
    }

    if (!changed) {
        return Result<bool>::Success(false);
    }

    if (auto reserved = mesh.sourceLods.TryReserve(after); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    SkeletalMeshLodRegroup regroup(mesh.sectionInfo.GetAllocator());
    if (auto read = regroup.Read(mesh, edit.groups); !read) {
        return Result<bool>::Failure(read.Error());
    }

    for (const SkeletalMeshLodChange& change : edit.changes) {
        SkeletalMeshSourceLod& lod = mesh.sourceLods[change.lod];
        if (lod.hasBakedSource && ReducesDifferently(lod.reduction, change.reduction)) {
            DropBakedSource(lod);
        }

        lod.reduction = change.reduction;
    }

    if (after < before) {
        EraseLods(mesh, static_cast<uint32>(after), before - after);
        regroup.RemoveLods(static_cast<uint32>(after), before - after);
    }

    if (after != before) {
        // 늘릴 때도 없는 LOD를 가리키던 항목이 새 LOD에 붙지 않게 한다.
        (void)mesh_sections::DropSectionInfoFrom(mesh.sectionInfo, math::Min(before, after));
    }

    if (auto written = regroup.Write(mesh, false, lost); !written) {
        return Result<bool>::Failure(written.Error());
    }

    while (mesh.sourceLods.Size() < after) {
        auto added = AddReducedLod(mesh);
        if (added) {
            added =
                regroup.CopySectionValues(mesh, static_cast<uint32>(mesh.sourceLods.Size()) - 1);
        }

        if (!added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(true);
}

Result<void> RemoveSkeletalMeshLod(SkeletalMesh& mesh, uint32 lod,
                                   Span<const SkeletalLodGroupNames> groups,
                                   Array<LostClothBinding>& lost) noexcept {
    using namespace skeletal_mesh_lod_editing;
    if (lod == 0 || lod >= mesh.sourceLods.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SkeletalMeshLodRegroup regroup(mesh.sectionInfo.GetAllocator());
    if (auto read = regroup.Read(mesh, groups); !read) {
        return read;
    }

    Array<LodCounts> counts(mesh.sectionInfo.GetAllocator());
    if (auto reserved = counts.TryReserve(mesh.sourceLods.Size()); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < mesh.sourceLods.Size(); ++index) {
        (void)counts.TryPushBack(EstimateCounts(mesh, index));
    }

    const LodCounts removed = counts[lod];
    const uint32 heir = FindHeir(mesh, lod);
    const uint32 earlier = EarlierBase(mesh, lod);
    const uint32 fallback = earlier != MeshNoIndex ? earlier : PreviousAuthoredLod(mesh, lod);
    if (heir != MeshNoIndex) {
        const LodCounts raw = CountsOf(mesh.sourceLods[lod].source);
        HandOverSource(mesh, lod, heir);
        regroup.MoveSource(lod, heir);
        RescaleReduction(mesh.sourceLods[heir].reduction, removed, raw, counts[heir]);
    }

    PassScreenSizes(mesh, lod);
    EraseLods(mesh, lod, 1);
    regroup.RemoveLods(lod, 1);
    mesh_sections::RemoveSectionInfoLod(mesh.sectionInfo, lod);
    // 앞 LOD부터 고쳐야 새 기준의 수가 맞는다.
    for (uint32 index = lod; index < mesh.sourceLods.Size(); ++index) {
        SkeletalMeshSourceLod& later = mesh.sourceLods[index];
        int32& base = later.reduction.baseLod;
        if (base > static_cast<int32>(lod)) {
            --base;
            continue;
        }

        if (base != static_cast<int32>(lod)) {
            continue;
        }

        // 물려받은 LOD(번호가 하나 당겨졌다)보다 앞이면 그것을 줄일 수 없다.
        const uint32 next = heir != MeshNoIndex && index >= heir ? heir - 1 : fallback;
        base = static_cast<int32>(next);
        if (IsSkeletalMeshLodGenerated(later, static_cast<int32>(index))) {
            RescaleReduction(later.reduction, removed, EstimateCounts(mesh, next),
                             counts[index + 1]);
        }
    }

    return regroup.Write(mesh, true, lost);
}

Result<void> RemoveSkeletalMeshLodGeometry(SkeletalMesh& mesh, uint32 lod,
                                           Span<const SkeletalLodGroupNames> groups,
                                           Array<LostClothBinding>& lost) noexcept {
    using namespace skeletal_mesh_lod_editing;
    if (lod == 0 || lod >= mesh.sourceLods.Size() ||
        (!mesh.sourceLods[lod].hasSource && !mesh.sourceLods[lod].hasBakedSource)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SkeletalMeshLodRegroup regroup(mesh.sectionInfo.GetAllocator());
    if (auto read = regroup.Read(mesh, groups); !read) {
        return read;
    }

    SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    Allocator& allocator = mesh.sourceLods.GetAllocator();
    const LodCounts before = EstimateCounts(mesh, lod);
    // 앞 LOD를 줄이는 설정이면 그 설정이 이제 쓰이므로 두고, 아니면 전의 크기를 목표로 삼는다.
    // baked만 있던 LOD의 자기 번호 기준은 없는 원본을 가리키므로 아닌 쪽이다.
    const bool aims = source.reduction.baseLod == static_cast<int32>(lod) ||
                      EarlierBase(mesh, lod) == MeshNoIndex;
    source.hasSource = false;
    source.source = MeshSourceData(allocator);
    DropBakedSource(source);
    source.importFile = MeshLodImportFile(allocator);
    source.importedWithBase = false;
    source.morphFiles.Clear();
    int32& base = source.reduction.baseLod;
    if (base == static_cast<int32>(lod)) {
        base = static_cast<int32>(lod) - 1;
    }

    if (aims) {
        bool replaced = false;
        const uint32 from = SkeletalReductionBase(source, lod, replaced);
        AimFor(source.reduction, before, EstimateCounts(mesh, from));
    }

    return regroup.Write(mesh, false, lost);
}

} // namespace rocks
