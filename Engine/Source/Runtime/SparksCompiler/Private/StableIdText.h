#pragma once

#include <SparksCompiler/BindingSchema.h>
#include <SparksVm/Bytecode.h>

namespace rocks::sparks::detail {

// 안정 ID 글자(manifest·binding schema `id` — 32자리 소문자 hex, 읽을 때 검사했다)를 high·low로
// 푼다(앞 16자리 high — 엔진 Guid와 같다). 형식이 다르면 0이다.
inline BytecodeStableId ParseStableIdHex(StringView text) noexcept {
    BytecodeStableId id;
    if (text.ByteCount() != StableIdHexDigits) {
        return id;
    }

    constexpr usize HalfDigits = StableIdHexDigits / 2;
    for (usize index = 0; index < StableIdHexDigits; ++index) {
        const char c = text.Data()[index];
        const uint64 digit = c >= 'a' ? uint64(c - 'a' + 10) : uint64(c - '0');
        uint64& half = index < HalfDigits ? id.high : id.low;
        half = (half << 4) | digit;
    }

    return id;
}

} // namespace rocks::sparks::detail
