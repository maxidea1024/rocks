#include "HexDigest.h"

namespace rocks::detail {
namespace {

int HexValue(char value) noexcept {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }

    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }

    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }

    return -1;
}

} // namespace

void WriteHexDigest(const uint8* bytes, usize count, char* out) noexcept {
    constexpr char Digits[] = "0123456789abcdef";
    for (usize index = 0; index < count; ++index) {
        out[index * 2u] = Digits[bytes[index] >> 4];
        out[index * 2u + 1u] = Digits[bytes[index] & 0x0Fu];
    }

    out[count * 2u] = '\0';
}

bool ReadHexDigest(StringView text, uint8* bytes, usize count) noexcept {
    if (text.ByteCount() != count * 2u) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        const int high = HexValue(text.Data()[index * 2u]);
        const int low = HexValue(text.Data()[index * 2u + 1u]);
        if (high < 0 || low < 0) {
            return false;
        }

        bytes[index] = static_cast<uint8>((high << 4) | low);
    }

    return true;
}

} // namespace rocks::detail
