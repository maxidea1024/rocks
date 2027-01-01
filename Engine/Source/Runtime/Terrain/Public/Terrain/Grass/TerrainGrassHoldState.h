#pragma once

#include <Base/Types.h>

namespace rocks {

// 미리 심기 핸들(TerrainGrassHold)의 상태다.
enum class TerrainGrassHoldState : uint8 {
    // 쥔 것이 없다. World가 끝난 핸들도 이것이다.
    Empty,
    // 화면에 그리지 않는 World다(서버). 기다림이 아니다. 렌더 연결이 붙으면 Loading이 된다.
    NoRenderer,
    // 심거나 메시를 준비하는 중이다. 쥔 뒤 첫 Tick까지도 이것이다.
    Loading,
    // 마지막 Tick에 본 대로면, 카메라를 그 자리로 옮긴 프레임에 grass가 보인다. 더 기다려도 나아질
    // 것이 없다.
    Ready,
};

} // namespace rocks
