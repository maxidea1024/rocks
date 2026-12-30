#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPolyteCellShape.h"
#include "TerrainPolyteGrid.h"

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MeshSource/MeshSource.h>
#include <TerrainTools/Polyte/TerrainPolyteMesh.h>

namespace rocks {

// component의 격자를 메시 소스의 다각형으로 쓴다(Docs/Design/Terrain 16.4절). 같은 자리의 정점과,
// 자리와 weightmap 좌표가 같은 코너를 한 번만 만든다.
//
// 사용 예:
//   TerrainPolyteWriter writer(mesh);
//   if (auto begun = writer.Begin(); !begun) { return begun; }
//   auto added = writer.AddComponent(grid, "Component_0_0", offset, sectionBase);
class TerrainPolyteWriter {
public:
    explicit TerrainPolyteWriter(MeshSource& mesh) noexcept
        : mesh_(mesh), vertices_(mesh.GetAllocator()), corners_(mesh.GetAllocator()),
          edges_(mesh.GetAllocator()) {
    }

    // 속성을 만든다. mesh는 비어 있어야 한다. 오류: 할당 실패.
    Result<void> Begin() noexcept;

    // 다각형 묶음 하나를 더한다. offset은 메시 원점에서 센 component의 자리이고 sectionBase는
    // 지형에서 센 자리다(quad). 오류: 할당 실패, 요소 수가 상한을 넘으면 CapacityExceeded.
    Result<void> AddComponent(const TerrainPolyteGrid& grid, StringView slotName, IntVec2 offset,
                              IntVec2 sectionBase) noexcept;

private:
    // 점의 종류다. 격자점, x 방향 변을 자른 점, y 방향 변을 자른 점이고 자른 점은 변의 앞 끝으로
    // 가리킨다.
    enum class PointKind : uint8 {
        Grid,
        CutX,
        CutY
    };

    struct PointKey {
        PointKind kind = PointKind::Grid;
        int32 x = 0;
        int32 y = 0;
    };

    // 코너 하나의 값이다. 수평 자리는 component 안의 quad다.
    struct PointValue {
        Vec3 position{};
        Vec3 normal{};
        Vec2 weightmap{};
    };

    static PointKey KeyOf(const TerrainPolyteCellShape& shape, int32 point, int32 x,
                          int32 y) noexcept;
    PointValue GridPoint(int32 x, int32 y) const noexcept;
    PointValue ValueOf(const PointKey& key) const noexcept;
    Result<uint32> CornerOf(const PointKey& key) noexcept;
    Result<void> AddCell(int32 x, int32 y, uint32 group) noexcept;
    Result<void> AddEdges() noexcept;

    MeshSource& mesh_;
    // 점마다의 정점과 코너 번호다. 만들지 않았으면 MeshNoIndex다.
    Array<uint32> vertices_;
    Array<uint32> corners_;
    // 지금 component의 다각형 변이다(작은 정점 번호가 위 32 bit).
    Array<uint64> edges_;
    const TerrainPolyteGrid* grid_ = nullptr;
    IntVec2 offset_{};
    IntVec2 sectionBase_{};
    uint32 normal_ = MeshNoAttribute;
    uint32 tangent_ = MeshNoAttribute;
    uint32 binormalSign_ = MeshNoAttribute;
    uint32 texCoord_ = MeshNoAttribute;
    uint32 slotName_ = MeshNoAttribute;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
