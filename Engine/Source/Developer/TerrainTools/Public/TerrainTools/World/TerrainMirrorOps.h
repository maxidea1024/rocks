#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <TerrainTools/World/TerrainMirrorValues.h>

namespace rocks {

class TerrainChangeSink;
class World;

// World에 놓인 지형의 한쪽을 선 너머로 뒤집거나 돌려 옮긴다(Docs/Design/Terrain 8.9.7절 — UE
// FLandscapeToolMirror::ApplyMirror). edit layer 하나의 높이와, 그 layer에 칠한 모든 칠 layer의
// weight와 구멍을 옮긴다. 다른 edit layer, alpha, 선택 영역은 보지 않는다. point는 선이 지나는
// 자리(정점 좌표)다.
//
// - 선이 가운데가 아니면 짧은 쪽에는 옮겨 올 정점이 없는 곳이 생긴다. 높이는 지형 끝의 값이
//   이어지고 weight는 그대로다.
// - 소스의 빈 칸(component가 없는 칸)은 이웃에서 이어 받은 높이를 준다. 이웃도 없는 칸이면 도착
//   쪽이 그대로다. weight는 늘 그대로다.
// - 도착 쪽의 빈 칸에는 아무것도 쓰지 않는다.
//
// 바꾼 값은 sink가 기록하고 병합은 예약만 한다. 병합 처리(TerrainWorldMerge::Process)와 undo 묶음은
// 부르는 쪽이 한다.
//
// 사용 예:
//   TerrainMirrorValues values;
//   values.operation = TerrainMirrorOperation::MinusXToPlusX;
//   values.smoothingWidth = 4;
//   auto changed = MirrorTerrain(world, terrainGuid, layerGuid, values, Vec2d(63.0, 63.0), sink);
//
// 결과는 달라진 정점의 사각형(max는 들지 않는다)이다. 이미 대칭이면 비어 있고 기록과 예약도 없다.
// 오류:
// - 유효하지 않은 values나, 선이 지형 정점의 안쪽을 지나지 않으면 InvalidArgument
// - World의 다른 편집이 진행 중이면 Busy
// - 지형, 주인, layer가 없으면 NotFound
// - 고칠 수 없는 layer PermissionDenied(까닭은 CheckTerrainToolLayer)
// - 할당 실패 OutOfMemory
// - 읽기, 기록, 예약의 오류(Error 로그)
// 칠 layer를 하나씩 쓰므로, 도중에 실패하면 앞의 것은 이미 바뀌어 있다. 부르는 쪽이 기록을
// 되돌린다. 게임 스레드 전용이다.
ROCKS_TERRAINTOOLS_API Result<IntRect> MirrorTerrain(World& world, const Guid& terrainGuid,
                                                     const Guid& layerGuid,
                                                     const TerrainMirrorValues& values, Vec2d point,
                                                     TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
