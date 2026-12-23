#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

// 높이를 little-endian 16 bit로 bytes 끝에 잇는다. 오류: 할당 실패 OutOfMemory.
inline Result<void> AppendLittleEndianHeights(Span<const uint16> heights,
                                              Array<uint8>& bytes) noexcept {
    usize at = bytes.Size();
    if (auto resized = bytes.TryResize(at + heights.Size() * sizeof(uint16)); !resized) {
        return resized;
    }

    for (const uint16 height : heights) {
        bytes[at++] = static_cast<uint8>(height & 0xFF);
        bytes[at++] = static_cast<uint8>(height >> 8);
    }

    return Result<void>::Success();
}

} // namespace rocks
