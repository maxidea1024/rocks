#pragma once

#include <Base/Types.h>

namespace rocks {

// Polyte 메시 묶음 하나의 상태다(Docs/Design/Terrain 16.7절). 여럿에 맞으면 위의 것이다.
// 메시로 그릴 수 있는 것은 Ready뿐이고, 그때도 화면은 렌더러가 view마다 정한다(16.6절). 나머지는
// heightmap으로 그린다.
enum class TerrainPolyteGroupState : uint8 {
    // component끼리 그림자 같은 그리기 설정이 다르다.
    Mixed,
    // 최대 그리기 거리가 있다. 거리는 component마다 재므로 메시 하나로 나타낼 수 없다.
    DrawDistance,
    // 모든 component가 숨었다.
    Hidden,
    // 아직 정하지 못했다: 저장된 해시를 지금 데이터와 견주기 전이거나, 병합이나 렌더 자료를
    // 기다린다.
    Checking,
    // 저장된 묶음이 없거나 지금 지형과 다르다. 레벨을 저장하면 맞는다.
    Stale,
    // 모두 구멍이라 메시로 그릴 것이 없다.
    Empty,
    // 메시 에셋이나 칠 layer 조합 머티리얼이 없다.
    Missing,
    // 메시를 만들거나 읽는 중이다.
    Loading,
    Ready,
};

inline constexpr usize TerrainPolyteGroupStateCount = 9;

} // namespace rocks
