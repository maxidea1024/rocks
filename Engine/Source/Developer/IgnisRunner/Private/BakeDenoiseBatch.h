#pragma once

#include <Core/Containers/Span.h>

#include "BakeImageSize.h"

namespace rocks::ignis {

// 곧 함께 denoise할 그림들이다. BakeDenoiser가 필요한 메모리를 미리 헤아리는 데 쓴다.
struct BakeDenoiseBatch {
    // 그림들의 크기다. 같은 크기는 하나만 넣어도 된다. 비어 있으면 안 된다.
    Span<const BakeImageSize> images;
    // 함께 도는 수의 상한이다(1 이상).
    uint32 parallel = 1;
    // 함께 도는 수와 관계없이 부르는 쪽이 잡을 메모리(byte)다.
    uint64 callerBytes = 0;
    // 도는 그림마다 부르는 쪽이 더 잡을 메모리(byte)다.
    uint64 callerBytesPerImage = 0;
};

} // namespace rocks::ignis
