#include "MeshSectionEntries.h"

#include <MeshTools/StaticMeshLodAdjustment.h>
#include <MeshTools/StaticMeshLodGroup.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <TargetProfiles/TargetProfile.h>

// 정적 메시 LOD 그룹의 기본값과 보정이다(Docs/Design/MeshAnimationAssets 5.8.2절).
namespace rocks {

namespace {

namespace static_mesh_lod_group {

// TargetProfiles는 Mesh를 링크하지 않아 같은 enum과 한도를 따로 갖는다.
static_assert(static_cast<uint32>(MeshLodGroupTermination::Triangles) ==
                  static_cast<uint32>(MeshReductionTermination::Triangles) &&
              static_cast<uint32>(MeshLodGroupTermination::Vertices) ==
                  static_cast<uint32>(MeshReductionTermination::Vertices) &&
              static_cast<uint32>(MeshLodGroupTermination::Any) ==
                  static_cast<uint32>(MeshReductionTermination::Any));
static_assert(static_cast<uint32>(MeshLodGroupImportance::Off) ==
                  static_cast<uint32>(MeshFeatureImportance::Off) &&
              static_cast<uint32>(MeshLodGroupImportance::Lowest) ==
                  static_cast<uint32>(MeshFeatureImportance::Lowest) &&
              static_cast<uint32>(MeshLodGroupImportance::Low) ==
                  static_cast<uint32>(MeshFeatureImportance::Low) &&
              static_cast<uint32>(MeshLodGroupImportance::Normal) ==
                  static_cast<uint32>(MeshFeatureImportance::Normal) &&
              static_cast<uint32>(MeshLodGroupImportance::High) ==
                  static_cast<uint32>(MeshFeatureImportance::High) &&
              static_cast<uint32>(MeshLodGroupImportance::Highest) ==
                  static_cast<uint32>(MeshFeatureImportance::Highest));
static_assert(MeshLodGroupMaxLods == StaticMeshMaxLods);

MeshFeatureImportance ImportanceOf(MeshLodGroupImportance importance) noexcept {
    return static_cast<MeshFeatureImportance>(importance);
}

MeshFeatureImportance Shift(MeshFeatureImportance importance, int32 bias) noexcept {
    return static_cast<MeshFeatureImportance>(
        math::Clamp(static_cast<int32>(importance) + bias, int32{0},
                    static_cast<int32>(MeshFeatureImportance::Highest)));
}

// LOD lod까지의 최대 수다. 뒤 LOD는 앞 LOD의 것을 넘지 않는다.
uint32 LimitFor(const Array<uint32>& limits, uint32 lod) noexcept {
    uint32 limit = NumericLimits<uint32>::Max();
    for (usize index = 0; index <= lod && index < limits.Size(); ++index) {
        limit = math::Min(limit, limits[index]);
    }

    return limit;
}

bool HasSections(const StaticMesh& mesh, uint32 lod) noexcept {
    for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
        if (entry.lod == static_cast<int32>(lod)) {
            return true;
        }
    }

    return false;
}

// 그룹의 설정이 뒤 LOD lod를 줄이는지다. 줄이면 LOD 0에서 새로 만든다. 제 원본이 없어도 줄이지 않는
// LOD는 섹션 정보를 지킨다(UE SetLODGroup도 IsReductionActive만 본다).
bool ReducesLaterLod(const StaticMeshSourceLod& source, uint32 lod) noexcept {
    return lod != 0 && IsMeshReductionActive(source.reduction, source.source.vertexCount,
                                             source.source.triangleCount);
}

// 섹션 정보를 지키려면 표에 모두 적어야 하는 섹션 수다. 제 원본이나 baked 원본을 잃는 LOD는 섹션
// 정보가 일부만 있으면 기준 LOD의 값을 이어받아, 고친 값이 사라진다. 고친 값이 없으면 0이다.
uint32 SectionsToList(const StaticMesh& mesh, uint32 lod) noexcept {
    const StaticMeshSourceLod& source = mesh.sourceLods[lod];
    if ((!source.hasSource && !source.hasBakedSource) || !HasSections(mesh, lod)) {
        return 0;
    }

    const bool baked = source.hasBakedSource && IsStaticMeshLodGenerated(source);
    return baked ? source.bakedSource.polygonGroupCount : source.source.polygonGroupCount;
}

} // namespace static_mesh_lod_group

} // namespace

Result<const MeshLodGroup*> FindStaticMeshLodGroup(const TargetProfile& profile, NamePool& names,
                                                   Name name) noexcept {
    if (name.IsNone() || profile.meshLodGroups.IsEmpty()) {
        return Result<const MeshLodGroup*>::Success(nullptr);
    }

    auto lease = names.Acquire(name);
    if (!lease) {
        return Result<const MeshLodGroup*>::Failure(lease.Error());
    }

    return Result<const MeshLodGroup*>::Success(FindMeshLodGroup(profile, lease.Value().View()));
}

Result<StaticMeshLodAdjustment> FindStaticMeshLodAdjustment(const TargetProfile& profile,
                                                            NamePool& names,
                                                            const StaticMesh& mesh) noexcept {
    auto group = FindStaticMeshLodGroup(profile, names, mesh.lodGroup);
    if (!group) {
        return Result<StaticMeshLodAdjustment>::Failure(group.Error());
    }

    // 장치가 없는 프로필인지는 보지 않는다. 서버의 정밀 충돌도 같은 LOD 0에서 만든다.
    return Result<StaticMeshLodAdjustment>::Success(
        StaticMeshLodAdjustment{group.Value(), profile.polyte && mesh.virtualGeometry.enabled});
}

MeshReductionSettings MeshLodGroupReduction(const MeshLodGroup& group, uint32 lod) noexcept {
    using namespace static_mesh_lod_group;
    MeshReductionSettings settings;
    settings.percentTriangles = group.basePercentTriangles;
    settings.percentVertices = group.basePercentVertices;
    for (uint32 step = 0; step < lod; ++step) {
        settings.percentTriangles *= group.lodPercentTriangles;
        settings.percentVertices *= group.lodPercentVertices;
    }

    settings.maxTriangles = LimitFor(group.maxTriangles, lod);
    settings.maxVertices = LimitFor(group.maxVertices, lod);
    settings.terminationCriterion =
        static_cast<MeshReductionTermination>(group.terminationCriterion);
    settings.maxDeviation = group.maxDeviation;
    settings.pixelError = group.pixelError;
    settings.weldingThreshold = group.weldingThreshold;
    settings.hardAngleThreshold = group.hardAngleThreshold;
    settings.silhouetteImportance = ImportanceOf(group.silhouetteImportance);
    settings.textureImportance = ImportanceOf(group.textureImportance);
    settings.shadingImportance = ImportanceOf(group.shadingImportance);
    return settings;
}

MeshReductionSettings AdjustMeshReduction(const MeshLodGroup& group,
                                          const MeshReductionSettings& settings,
                                          uint32 lod) noexcept {
    using namespace static_mesh_lod_group;
    const float triangles =
        lod == 0 ? group.basePercentTrianglesScale : group.lodPercentTrianglesScale;
    const float vertices =
        lod == 0 ? group.basePercentVerticesScale : group.lodPercentVerticesScale;
    MeshReductionSettings adjusted = settings;
    adjusted.percentTriangles = math::Clamp(settings.percentTriangles * triangles, 0.0f, 1.0f);
    adjusted.percentVertices = math::Clamp(settings.percentVertices * vertices, 0.0f, 1.0f);
    adjusted.maxDeviation = math::Max(settings.maxDeviation + group.maxDeviationBias, 0.0f);
    adjusted.pixelError =
        math::Max(settings.pixelError + group.pixelErrorBias, MeshLodGroupMinPixelError);
    adjusted.weldingThreshold =
        math::Max(settings.weldingThreshold + group.weldingThresholdBias, 0.0f);
    adjusted.hardAngleThreshold = math::Clamp(
        settings.hardAngleThreshold + group.hardAngleThresholdBias, 0.0f, MeshLodGroupMaxHardAngle);
    adjusted.silhouetteImportance =
        Shift(settings.silhouetteImportance, group.silhouetteImportanceBias);
    adjusted.textureImportance = Shift(settings.textureImportance, group.textureImportanceBias);
    adjusted.shadingImportance = Shift(settings.shadingImportance, group.shadingImportanceBias);
    return adjusted;
}

int32 StaticMeshStreamedLodCount(int32 value, const MeshLodGroup* group,
                                 uint32 cookedLods) noexcept {
    int32 count = value;
    if (value < 0) {
        count = group != nullptr && group->supportLodStreaming
                    ? static_cast<int32>(group->streamedLods)
                    : 0;
    }

    const int32 most = cookedLods == 0 ? 0 : static_cast<int32>(cookedLods - 1);
    return math::Clamp(count, int32{0}, most);
}

Result<void> SetStaticMeshLodGroup(StaticMesh& mesh, Name name,
                                   const MeshLodGroup* group) noexcept {
    using namespace static_mesh_lod_group;
    if (group == nullptr) {
        mesh.lodGroup = name;
        return Result<void>::Success();
    }

    const usize before = mesh.sourceLods.Size();
    const usize after = before == 0 ? 0 : group->lodCount;
    const usize kept = math::Min(before, after);
    const bool renamed = mesh.lodGroup != name;

    // 메시를 고치기 전에 자리를 모두 잡는다.
    if (auto reserved = mesh.sourceLods.TryReserve(after); !reserved) {
        return reserved;
    }

    usize listed = mesh.sectionInfo.Size();
    for (uint32 lod = 0; !renamed && lod < kept; ++lod) {
        listed += SectionsToList(mesh, lod);
    }

    if (auto reserved = mesh.sectionInfo.TryReserve(listed); !reserved) {
        return reserved;
    }

    for (uint32 lod = 0; !renamed && lod < kept; ++lod) {
        if (auto wrote = mesh_sections::ListAllSections(mesh.sectionInfo, lod, lod,
                                                        SectionsToList(mesh, lod));
            !wrote) {
            return wrote;
        }
    }

    mesh.lodGroup = name;
    if (after < before) {
        (void)mesh.sourceLods.TryRemoveAt(after, before - after);
    }

    // 없는 LOD를 가리키던 항목이 새 LOD에 붙지 않게 한다.
    (void)mesh_sections::DropSectionInfoFrom(mesh.sectionInfo, kept);
    while (mesh.sourceLods.Size() < after) {
        // 위에서 자리를 잡았다.
        auto added = mesh.sourceLods.TryEmplaceBack(mesh.sourceLods.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        added.Value()->build.dstLightmapIndex = mesh.lightMapCoordinateIndex;
    }

    for (uint32 lod = 0; lod < after; ++lod) {
        StaticMeshSourceLod& source = mesh.sourceLods[lod];
        source.reduction = MeshLodGroupReduction(*group, lod);
        if (source.hasBakedSource) {
            source.hasBakedSource = false;
            source.bakedSource = MeshSourceData(source.bakedSource.attributes.GetAllocator());
        }

        if (!ReducesLaterLod(source, lod)) {
            continue;
        }

        if (source.hasSource) {
            source.hasSource = false;
            source.source = MeshSourceData(source.source.attributes.GetAllocator());
            source.importedWithBase = false;
            source.importFile = MeshLodImportFile(mesh.sourceLods.GetAllocator());
        }

        if (renamed) {
            // 지우기만 하므로 실패하지 않는다.
            (void)mesh_sections::ReplaceLodSections(mesh.sectionInfo, lod, {});
        }
    }

    constexpr int32 LightMapStep = 4;
    mesh.lightMapResolution =
        (group->lightMapResolution + LightMapStep - 1) / LightMapStep * LightMapStep;
    mesh.autoComputeLodScreenSize = true;
    return Result<void>::Success();
}

} // namespace rocks
