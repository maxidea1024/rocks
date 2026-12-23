#include <MeshTools/Import/MeshLodImport.h>

#include <MeshTools/MeshLodEditing.h>
#include <MeshTools/MeshSectionEditing.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshSource/MeshSource.h>

#include "MeshLodImportSections.h"

// 메시 LOD 임포트의 데이터 단계다(Docs/Design/MeshEditor 10.14절).
namespace rocks {

namespace {

// 화면 크기를 손으로 정하는 메시의 새 LOD는 앞 LOD의 절반에서 바뀐다(스킨 메시와 같다).
constexpr float AddedLodScreenSizeScale = 0.5f;

// ref의 byte를 패키지의 저장 전 bulk로 옮기고 ref를 새 것으로 바꾼다.
Result<void> StageRef(EditorPackageSet& packages, AssetId id, MemoryBulkSource& bulk,
                      BulkDataRef& ref, Allocator& allocator) noexcept {
    auto bytes = bulk.ReadBulk(ref);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    Array<uint8> copy(allocator);
    if (auto copied = copy.TryAppend(bytes.Value()); !copied) {
        return copied;
    }

    auto staged = packages.StageBulk(id, Move(copy));
    if (!staged) {
        return Result<void>::Failure(staged.Error());
    }

    ref = staged.Value();
    return Result<void>::Success();
}

} // namespace

Result<void> StageMeshSource(EditorPackageSet& packages, AssetId id, const MeshSource& mesh,
                             NamePool& names, MeshSourceData& out) noexcept {
    Allocator& allocator = packages.Registry().ObjectAllocator();
    MemoryBulkSource bulk(allocator);
    MeshSourceData data(allocator);
    if (auto stored = mesh.Store(bulk, names, data); !stored) {
        return stored;
    }

    // 옮긴 것까지만 뗀다(그 뒤의 ref는 아직 메모리 bulk를 가리킨다).
    if (auto moved = StageRef(packages, id, bulk, data.topology, allocator); !moved) {
        return moved;
    }

    for (usize index = 0; index < data.attributes.Size(); ++index) {
        auto moved = StageRef(packages, id, bulk, data.attributes[index].data, allocator);
        if (moved) {
            continue;
        }

        (void)packages.UnstageBulk(id, data.topology);
        for (usize staged = 0; staged < index; ++staged) {
            (void)packages.UnstageBulk(id, data.attributes[staged].data);
        }

        return moved;
    }

    out = Move(data);
    return Result<void>::Success();
}

void UnstageMeshSource(EditorPackageSet& packages, AssetId id,
                       const MeshSourceData& data) noexcept {
    (void)packages.UnstageBulk(id, data.topology);
    for (const MeshAttributeRecord& record : data.attributes) {
        (void)packages.UnstageBulk(id, record.data);
    }
}

Result<void> ImportStaticMeshLod(StaticMesh& mesh, const MeshLodImportContext& context, uint32 lod,
                                 MeshLodImportInput&& input) noexcept {
    const usize count = mesh.sourceLods.Size();
    if (lod == 0 || lod > count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (lod == count && count >= StaticMeshMaxLods) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Allocator& allocator = context.registry.ObjectAllocator();
    Array<int32> slots(allocator);
    if (auto matched = mesh_import::EnsureGroupSlots(context, mesh.materialSlots, input.groups,
                                                     StaticMeshMaxMaterialSlots, slots);
        !matched) {
        return matched;
    }

    Array<uint32> previousOf(allocator);
    if (auto paired =
            mesh_import::MatchPreviousGroups(input.previousGroups, input.groups, previousOf);
        !paired) {
        return paired;
    }

    Array<MeshSectionInfoEntry> sections(allocator);
    if (auto built = mesh_import::RebuildLodSections(mesh.sectionInfo.View(), lod,
                                                     previousOf.View(), slots.View(), sections);
        !built) {
        return built;
    }

    const bool added = lod == count;
    if (added) {
        StaticMeshSourceLod made(allocator);
        made.build.recomputeNormals = input.recomputeNormals;
        made.build.recomputeTangents = input.recomputeTangents;
        // 모든 LOD가 메시의 라이트맵 좌표 번호를 함께 쓰므로 그 채널에 만든다.
        made.build.dstLightmapIndex = mesh.lightMapCoordinateIndex;
        // 화면 크기를 손으로 정하는 메시면 0으로 두지 않는다(0이면 새 LOD가 골라지지 않는다).
        if (!mesh.autoComputeLodScreenSize) {
            made.screenSize.defaultValue =
                mesh.sourceLods[lod - 1].screenSize.defaultValue * AddedLodScreenSizeScale;
        }

        made.reduction.baseLod = static_cast<int32>(lod);
        if (auto pushed = mesh.sourceLods.TryPushBack(Move(made)); !pushed) {
            return pushed;
        }
    }

    StaticMeshSourceLod& target = mesh.sourceLods[lod];
    if (!added && !target.hasSource) {
        target.reduction = MeshReductionSettings{};
        target.reduction.baseLod = static_cast<int32>(lod);
    }

    target.hasSource = true;
    target.source = Move(input.source);
    target.hasBakedSource = false;
    target.bakedSource = MeshSourceData(allocator);
    target.importedWithBase = false;
    target.importFile = Move(input.file);
    mesh.sectionInfo = Move(sections);
    if (!added) {
        return Result<void>::Success();
    }

    // 손으로 정하는 화면 크기가 앞 LOD보다 작지 않으면(앞 LOD가 0) 규칙대로 벌린다.
    const StaticMeshLodBuildChange change{.lod = lod, .build = target.build};
    auto sized = ApplyStaticMeshLodSettings(mesh, Span<const StaticMeshLodBuildChange>(&change, 1));
    return sized ? Result<void>::Success() : Result<void>::Failure(sized.Error());
}

} // namespace rocks
