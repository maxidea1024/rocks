#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks {

// 값을 little-endian으로 bytes 끝에 잇는다. 오류: 할당 실패 OutOfMemory.
template <class TSample>
Result<void> AppendLittleEndianSamples(Span<const TSample> values, Array<uint8>& bytes) noexcept {
    constexpr uint32 BitsPerByte = 8;
    usize at = bytes.Size();
    if (auto resized = bytes.TryResize(at + values.Size() * sizeof(TSample)); !resized) {
        return resized;
    }

    for (const TSample value : values) {
        for (uint32 index = 0; index < sizeof(TSample); ++index) {
            bytes[at++] = static_cast<uint8>(static_cast<uint32>(value) >> (index * BitsPerByte));
        }
    }

    return Result<void>::Success();
}

// bytes에 little-endian으로 놓인 index번째 값이다.
template <class TSample>
TSample LittleEndianSample(const uint8* bytes, usize index) noexcept {
    constexpr uint32 BitsPerByte = 8;
    uint32 value = 0;
    for (uint32 at = 0; at < sizeof(TSample); ++at) {
        value |= static_cast<uint32>(bytes[index * sizeof(TSample) + at]) << (at * BitsPerByte);
    }

    return static_cast<TSample>(value);
}

} // namespace rocks
