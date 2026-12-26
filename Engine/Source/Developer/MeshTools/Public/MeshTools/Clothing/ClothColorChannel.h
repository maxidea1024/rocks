#pragma once

#include <Base/Types.h>

namespace rocks {

// 마스크로 옮길 시뮬레이션 정점 색의 채널이다(CopyClothMaskFromVertexColor — UE
// ESourceColorChannel).
enum class ClothColorChannel : uint8 {
    Red,
    Green,
    Blue,
    Alpha,
};

} // namespace rocks
