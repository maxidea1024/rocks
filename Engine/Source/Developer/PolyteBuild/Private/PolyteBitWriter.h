#pragma once

#include <Platform/PlatformMath.h>
#include <Core/Containers/Span.h>

// 0으로 채운 uint 배열에 bit를 이어 적는다.
namespace rocks::polyte_build {

class BitWriter {
public:
    // words의 bit번째 bit부터 적는다.
    explicit BitWriter(Span<uint32> words, uint64 bit = 0) noexcept : words_(words), bit_(bit) {
    }

    // value의 아래 count(≤ 32) bit를 적는다. 그 위 bit는 0이어야 한다.
    void Put(uint32 value, uint32 count) noexcept {
        if (count == 0) {
            return;
        }

        const usize word = static_cast<usize>(bit_ / 32);
        const uint32 shift = static_cast<uint32>(bit_ % 32);
        words_[word] |= value << shift;
        if (shift + count > 32) {
            words_[word + 1] |= value >> (32 - shift);
        }

        bit_ += count;
    }

private:
    Span<uint32> words_;
    uint64 bit_ = 0;
};

// bits를 담는 uint 수다.
constexpr uint32 WordsForBits(uint64 bits) noexcept {
    return static_cast<uint32>((bits + 31) / 32);
}

// 0부터 range까지의 값을 담는 bit 수다.
constexpr uint32 BitsForRange(uint32 range) noexcept {
    return 32 - platform::PlatformMath::CountLeadingZeros32(range);
}

} // namespace rocks::polyte_build
