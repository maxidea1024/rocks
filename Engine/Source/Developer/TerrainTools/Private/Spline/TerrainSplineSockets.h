#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Terrain/Splines/TerrainSplineSocket.h>

namespace rocks {

class TerrainSplineMeshSource;
struct TerrainSplineMeshInfo;
struct TerrainSplineNetwork;
struct TerrainSplinePointValues;

// segment의 끝이 붙을 socket을 고른다(Docs/Design/Terrain 8.13.3절). 값만 바꾼다.

// point의 메시 mesh에서 destination(spline 좌표)을 향한 가장 좋은 socket이다. 점수가 같으면 앞의
// 것이다. socket이 없으면 빈 값이다(UE ULandscapeSplineControlPoint::GetBestConnectionTo).
TerrainSplineSocket BestTerrainSplineSocket(const TerrainSplinePointValues& point,
                                            const TerrainSplineMeshInfo& mesh,
                                            const Vec3d& destination) noexcept;

// 두 점을 막 이은 segment의 두 socket을 고른다. 서로 상대 점의 자리를 향한다(UE AddSegment). 메시가
// 없거나 읽지 못한 끝은 비운다. 오류: 할당 실패.
Result<void> ConnectNewTerrainSplineSegment(TerrainSplineNetwork& network, uint32 segment,
                                            TerrainSplineMeshSource& meshes) noexcept;

// point에 이어진 끝들의 socket을 다시 고른다(UE AutoSetConnections). isAll이면 모두, 아니면 지금
// 메시에 없는 것만이다. 남긴 socket의 자리와 회전은 메시의 지금 값으로 맞춘다. 다시 고른 끝은
// 접선 길이를 양수로 하고, socket이 없으면 먼 끝을 향하게 부호를 고른다. 메시를 읽지 못한 점은
// 그대로다. 오류: 할당 실패.
Result<void> ReconnectTerrainSplinePoint(TerrainSplineNetwork& network, uint32 point, bool isAll,
                                         TerrainSplineMeshSource& meshes) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
