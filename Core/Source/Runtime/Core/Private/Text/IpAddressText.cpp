#include <Core/Text/IpAddressText.h>

namespace rocks {
namespace {

constexpr usize Ipv4MaxOctetDigits = 3;
constexpr uint32 Ipv4MaxOctet = 255;
constexpr usize Ipv6PieceBytes = 2;
constexpr usize Ipv6PieceCount = Ipv6ByteCount / Ipv6PieceBytes;
constexpr usize Ipv6MaxPieceDigits = 4;
// 아직 "::"를 만나지 않았다.
constexpr usize Ipv6NotCompressed = Ipv6PieceCount + 1;

int32 IpHexValue(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }

    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }

    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }

    return -1;
}

bool ParseIpv4(StringView text, uint8* bytes) noexcept {
    const char* data = text.Data();
    const usize end = text.ByteCount();
    usize index = 0;
    for (usize part = 0; part < Ipv4ByteCount; ++part) {
        if (part != 0) {
            if (index >= end || data[index] != '.') {
                return false;
            }

            ++index;
        }

        const usize start = index;
        uint32 value = 0;
        while (index < end && data[index] >= '0' && data[index] <= '9' &&
               index - start < Ipv4MaxOctetDigits) {
            value = value * 10 + static_cast<uint32>(data[index] - '0');
            ++index;
        }

        const usize digits = index - start;
        if (digits == 0 || value > Ipv4MaxOctet || (digits > 1 && data[start] == '0')) {
            return false;
        }

        bytes[part] = static_cast<uint8>(value);
    }

    return index == end;
}

bool ParseIpv6(StringView text, uint8* bytes) noexcept {
    const char* data = text.Data();
    const usize end = text.ByteCount();
    usize count = 0;                      // 채운 조각 수
    usize compressed = Ipv6NotCompressed; // "::"가 있던 조각 자리
    usize index = 0;
    if (end >= 2 && data[0] == ':' && data[1] == ':') {
        compressed = 0;
        index = 2;
    }

    while (index < end) {
        usize tokenEnd = index;
        bool dotted = false;
        while (tokenEnd < end && data[tokenEnd] != ':') {
            dotted = dotted || data[tokenEnd] == '.';
            ++tokenEnd;
        }

        if (dotted) {
            // 끝의 IPv4 표기는 조각 두 개에 해당한다.
            if (tokenEnd != end || count + 2 > Ipv6PieceCount ||
                !ParseIpv4(text.SliceBytes(index, tokenEnd - index),
                           bytes + count * Ipv6PieceBytes)) {
                return false;
            }

            count += 2;
            break;
        }

        const usize digits = tokenEnd - index;
        if (digits == 0 || digits > Ipv6MaxPieceDigits || count == Ipv6PieceCount) {
            return false;
        }

        uint32 value = 0;
        for (usize position = index; position < tokenEnd; ++position) {
            const int32 digit = IpHexValue(data[position]);
            if (digit < 0) {
                return false;
            }

            value = value << 4 | static_cast<uint32>(digit);
        }

        bytes[count * Ipv6PieceBytes] = static_cast<uint8>(value >> 8);
        bytes[count * Ipv6PieceBytes + 1] = static_cast<uint8>(value);
        ++count;
        if (tokenEnd == end) {
            break;
        }

        index = tokenEnd + 1;
        if (index == end) {
            return false; // 끝의 단일 ':'
        }

        if (data[index] == ':') {
            if (compressed != Ipv6NotCompressed) {
                return false; // "::"는 한 번만 허용한다.
            }

            compressed = count;
            ++index;
        }
    }

    if (compressed == Ipv6NotCompressed) {
        return count == Ipv6PieceCount;
    }

    if (count == Ipv6PieceCount) {
        return false; // "::"는 0인 조각을 하나 이상 대신해야 한다.
    }

    // "::" 뒤의 조각을 끝으로 민다.
    const usize tail = (count - compressed) * Ipv6PieceBytes;
    const usize from = compressed * Ipv6PieceBytes;
    for (usize offset = 1; offset <= tail; ++offset) {
        bytes[Ipv6ByteCount - offset] = bytes[from + tail - offset];
    }

    for (usize position = from; position < Ipv6ByteCount - tail; ++position) {
        bytes[position] = 0;
    }

    return true;
}

} // namespace

Result<Ipv4Bytes> TryParseIpv4Text(StringView text) noexcept {
    Ipv4Bytes address;
    if (!ParseIpv4(text, address.bytes)) {
        return Result<Ipv4Bytes>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Ipv4Bytes>::Success(address);
}

Result<Ipv6Bytes> TryParseIpv6Text(StringView text) noexcept {
    Ipv6Bytes address;
    if (!ParseIpv6(text, address.bytes)) {
        return Result<Ipv6Bytes>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Ipv6Bytes>::Success(address);
}

} // namespace rocks
