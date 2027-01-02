#include "PipelineCacheKey.h"

#include <Core/Hash/TypeHash.h>
#include <string.h>

namespace rocks::render {

void PipelineCacheKey::UpdateHash() noexcept {
    // 코드의 해시는 이미 고르게 퍼져 있어 앞부분만 섞는다. 같은지는 operator==가 온전히 견준다.
    uint64 vertex = 0;
    uint64 pixel = 0;
    memcpy(&vertex, code.bytes, sizeof(vertex));
    memcpy(&pixel, pixelCode.bytes, sizeof(pixel));
    hash =
        HashCombine(HashCombine(MixHash(vertex), pixel), state != nullptr ? state->Key().hash : 0);
}

} // namespace rocks::render
