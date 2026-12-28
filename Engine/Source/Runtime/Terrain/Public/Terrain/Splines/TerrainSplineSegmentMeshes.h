#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.h>
#include <Terrain/Splines/TerrainSplineSegmentMesh.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// segment의 메시 값 가운데 할당이 드는 것이다(Docs/Design/Terrain 8.13.2절). 뜻은
// TerrainSplineSegment의 같은 필드와 같다. TerrainSplineSegmentValues::meshes가
// TerrainSplineShared로 쥔다.
struct ROCKS_TERRAIN_API TerrainSplineSegmentMeshes {
    TerrainSplineSegmentMeshes() noexcept;

    Array<TerrainSplineSegmentMesh> meshes;
    TerrainSplineMeshSettings rendering;

    // 새 segment의 값이다(메시가 없다).
    static const TerrainSplineSegmentMeshes& Default() noexcept;

    bool IsSame(const TerrainSplineSegmentMeshes& other) const noexcept;

    // 두 값의 사본이다. 오류: 할당 실패.
    static Result<TerrainSplineSegmentMeshes>
    Copy(const Array<TerrainSplineSegmentMesh>& meshes,
         const TerrainSplineMeshSettings& rendering) noexcept;
};

} // namespace rocks
