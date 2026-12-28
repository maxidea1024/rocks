#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

namespace rocks {

// ResolveLayeredWeights가 푸는 칠 layer 하나의 weight다(Docs/Design/Terrain 8.10.6절).
struct TerrainLayeredWeights {
    // 정점마다의 weight다. 제자리에서 바뀐다. 한 번에 푸는 layer는 모두 수가 같아야 한다.
    Span<uint8> values = {};
    // 다른 layer와 합을 맞추는 layer인지다(칠 layer 정의의 섞기 방식이 None이면 거짓). 거짓이면
    // 줄지도 않고 아래 layer를 줄이지도 않는다.
    bool isBlended = true;
};

} // namespace rocks
