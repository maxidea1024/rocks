#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 칠 layer 조작을 거부한 까닭이다(Docs/Design/Terrain 8.10.4절 — UE Target Layers 목록의 이름
// 검사). 질의 함수(CheckTerrainTargetLayerName)가 돌려주고 화면은 이 값으로 문구를 고른다. 조작
// 함수는 None이 아니면 InvalidArgument와 Warning 하나로 끝낸다. 에디터 데이터 빌드에만 있다.
//
// 사용 예:
//   auto refusal = CheckTerrainTargetLayerName(world, terrain, "Grass", current);
//   const bool ok = refusal && refusal.Value() == TerrainTargetLayerRefusal::None;
enum class TerrainTargetLayerRefusal : uint8 {
    // 거부하지 않는다.
    None,
    // 이름이 비었다("None"도 빈 이름이다).
    EmptyName,
    // 구멍 layer의 이름이다. 엔진이 쓴다.
    ReservedName,
    // 같은 이름(ASCII 대소문자 무시)의 칠 layer가 있다.
    NameExists,
    // 구멍 layer의 layer info다. 엔진이 쓴다.
    ReservedLayerInfo,
    // 다른 칠 layer가 그 layer info를 쓴다.
    LayerInfoInUse,
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
