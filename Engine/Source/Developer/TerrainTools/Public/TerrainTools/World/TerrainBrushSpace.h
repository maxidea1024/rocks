#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

class TerrainInfo;
class TerrainWorldSubsystem;

// 붓이 놓이는 지형의 자리와 크기다(Docs/Design/Terrain 8.9.4절). 정점 좌표가 붓의 좌표이고, cm로
// 적은 설정은 이 값으로 정점 수가 된다.
//
// 사용 예:
//   const Optional<TerrainBrushSpace> space = TerrainBrushSpace::Of(subsystem, terrainGuid);
//   circle.radius = static_cast<float>(brushRadius / space->VertexSpacing());
struct ROCKS_TERRAINTOOLS_API TerrainBrushSpace {
    // component를 찾는 색인이다. 비지 않는다(Of가 채운다). 이 값을 가진 동안 지형을 등록하거나
    // 해제하면 안 된다.
    const TerrainInfo* info = nullptr;
    Transform toWorld;
    // 지형의 정점 사각형이다(max는 들지 않는다).
    IntRect extent;
    // component 한 변의 quad 수다.
    int32 quads = 1;

    // 지형이 색인에 없거나 component가 하나도 없으면 빈 값이다.
    static Optional<TerrainBrushSpace> Of(TerrainWorldSubsystem& subsystem,
                                          const Guid& terrainGuid) noexcept;

    // 이웃한 두 정점 사이의 거리(cm)다. X의 scale이고(UE) 0 이상이다.
    double VertexSpacing() const noexcept;

    // extent의 정점 수다. 높이 파일로 다룰 수 있는 상한을 넘으면 빈 값이다.
    Optional<TerrainFileSize> VertexSize() const noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
