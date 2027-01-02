#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Nodes/PlantCollisionMode.h>
#include <PlantGraph/Nodes/PlantExportMeshType.h>
#include <PlantGraph/Nodes/PlantExportPolicy.h>

namespace rocks::plant {

// Export 노드의 설정이다(Docs/Design/Foliage 19.2절 — UE FPVExportParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantExportSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantExportSettings(Allocator& allocator) noexcept
        : folder(allocator), assetName(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantExportSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 폴더와 이름은 내보낼 때 본다. 늘 성공한다.
    static Result<void> Validate(const PlantExportSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Asset",
                   Help = "The folder of the mesh, for example /Game/Trees. Empty means the folder "
                          "of the graph.")
    String folder;
    ROCKS_PROPERTY(Edit, Category = "Asset", DisplayName = "Name",
                   Help = "The name of the mesh. Empty means the name of the graph followed by "
                          "_Mesh. The skeleton and the physics asset add _Skeleton and _Physics to "
                          "the name of the mesh.")
    String assetName;
    ROCKS_PROPERTY(Edit, Category = "Asset",
                   Help =
                       "What to do when the mesh exists. Replace changes the same mesh, so plants "
                       "in levels update. Append makes a new mesh with a number. Skip keeps the "
                       "mesh as it is.")
    PlantExportPolicy existingAsset = PlantExportPolicy::Replace;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "A skeletal mesh bends in the wind. A static mesh has no bones.")
    PlantExportMeshType meshType = PlantExportMeshType::Skeletal;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "Adds the leaves. Clear it to export only the trunk and the branches.")
    bool exportFoliage = true;
    ROCKS_PROPERTY(Edit, Category = "Mesh", EnableIf = "exportFoliage",
                   Help =
                       "Keeps each leaf mesh once and places it many times. Clear it to copy the "
                       "triangles of every leaf into one large mesh.")
    bool createAssembly = true;
    ROCKS_PROPERTY(Edit, Category = "Mesh",
                   Help = "How the mesh keeps its shape far away. Voxelize suits leaves.")
    VirtualGeometryShapePreservation shapePreservation = VirtualGeometryShapePreservation::Voxelize;
    ROCKS_PROPERTY(Edit, Category = "Collision",
                   Help = "Branches that get capsules to collide with.")
    PlantCollisionMode collision = PlantCollisionMode::None;
};

} // namespace rocks::plant
