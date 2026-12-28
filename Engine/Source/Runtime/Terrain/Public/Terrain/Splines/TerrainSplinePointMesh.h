#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Splines/TerrainSplineMeshSettings.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 점의 메시 값 가운데 할당이 드는 것이다(Docs/Design/Terrain 8.13.2절). 뜻은 TerrainSplinePoint의
// 같은 필드와 같다. TerrainSplinePointValues::mesh가 TerrainSplineShared로 쥔다.
struct ROCKS_TERRAIN_API TerrainSplinePointMesh {
    TerrainSplinePointMesh() noexcept;

    SoftObjectRef<StaticMesh> mesh;
    Array<SoftObjectRef<MaterialBase>> materialOverrides;
    TerrainSplineMeshSettings rendering;

    // 새 점의 값이다(메시가 없다).
    static const TerrainSplinePointMesh& Default() noexcept;

    bool IsSame(const TerrainSplinePointMesh& other) const noexcept;

    // 세 값의 사본이다. 오류: 할당 실패.
    static Result<TerrainSplinePointMesh>
    Copy(const SoftObjectRef<StaticMesh>& mesh,
         const Array<SoftObjectRef<MaterialBase>>& materialOverrides,
         const TerrainSplineMeshSettings& rendering) noexcept;
};

} // namespace rocks
