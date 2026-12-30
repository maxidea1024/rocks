#include <NetBase/NetAddress.h>

#include <Base/NumericLimits.h>
#include <Core/Text/NumberText.h>
#include <Platform/Memory.h>

namespace rocks::net {
namespace {

constexpr usize Ipv6PieceCount = 8;
constexpr uint8 Ipv4LoopbackPrefix = 127;
constexpr usize MappedZeroBytes = 10;
constexpr usize MappedPrefixBytes = Ipv6ByteCount - Ipv4ByteCount;
constexpr uint8 MappedMarker = 0xFF;
// 가려 쓸 때 남기는 조각 수다(48 bit — 뒤 80 bit를 가린다).
constexpr usize MaskedIpv6Pieces = 3;
constexpr usize MaskedProviderBytes = 4;

// ::ffff:a.b.c.d인지 본다.
bool IsMappedIpv4(const Ipv6Bytes& address) noexcept {
    for (usize index = 0; index < MappedZeroBytes; ++index) {
        if (address.bytes[index] != 0) {
            return false;
        }
    }

    return address.bytes[MappedZeroBytes] == MappedMarker &&
           address.bytes[MappedZeroBytes + 1] == MappedMarker;
}

// link-local 주소(fe80::/10)와 link-local multicast(ff02::/16)는 망마다 따로라 scope가 주소의
// 일부다.
bool NeedsScope(const Ipv6Bytes& address) noexcept {
    return (address.bytes[0] == 0xFE && (address.bytes[1] & 0xC0) == 0x80) ||
           (address.bytes[0] == 0xFF && (address.bytes[1] & 0x0F) == 0x02);
}

uint32 Ipv6Piece(const uint8* bytes, usize index) noexcept {
    return static_cast<uint32>(bytes[index * 2] << 8 | bytes[index * 2 + 1]);
}

// RFC 5952: 0인 조각이 둘 이상 이어진 가장 긴 구간(같으면 앞의 것)을 "::"로 줄인다.
void AppendIpv6(StringBuilderBase& out, const uint8* bytes) noexcept {
    usize bestStart = Ipv6PieceCount;
    usize bestCount = 1;
    for (usize index = 0; index < Ipv6PieceCount;) {
        usize run = 0;
        while (index + run < Ipv6PieceCount && Ipv6Piece(bytes, index + run) == 0) {
            ++run;
        }

        if (run > bestCount) {
            bestStart = index;
            bestCount = run;
        }

        index += run + 1;
    }

    for (usize index = 0; index < Ipv6PieceCount;) {
        if (index == bestStart) {
            out.Append("::");
            index += bestCount;
            continue;
        }

        if (index != 0 && index != bestStart + bestCount) {
            out.Append(":");
        }

        out.AppendFormat("{:x}", Ipv6Piece(bytes, index));
        ++index;
    }
}

bool TryParsePort(StringView text, uint16& port) noexcept {
    // TryParseUInt32는 앞의 '+'를 받으므로 첫 글자를 따로 본다.
    if (text.IsEmpty() || text.Data()[0] == '+') {
        return false;
    }

    const auto value = TryParseUInt32(text);
    if (!value || value.Value() == 0 || value.Value() > NumericLimits<uint16>::Max()) {
        return false;
    }

    port = static_cast<uint16>(value.Value());
    return true;
}

} // namespace

NetAddress NetAddress::Ipv4(const Ipv4Bytes& address, uint16 port) noexcept {
    NetAddress result;
    result.kind_ = NetAddressKind::Ipv4;
    result.byteCount_ = Ipv4ByteCount;
    result.port_ = port;
    platform::MemoryCopy(result.bytes_, address.bytes, Ipv4ByteCount);
    return result;
}

NetAddress NetAddress::Ipv6(const Ipv6Bytes& address, uint16 port, uint32 scope) noexcept {
    if (IsMappedIpv4(address)) {
        Ipv4Bytes mapped;
        platform::MemoryCopy(mapped.bytes, address.bytes + MappedPrefixBytes, Ipv4ByteCount);
        return Ipv4(mapped, port);
    }

    NetAddress result;
    result.kind_ = NetAddressKind::Ipv6;
    result.byteCount_ = Ipv6ByteCount;
    result.port_ = port;
    result.number_ = NeedsScope(address) ? scope : 0;
    platform::MemoryCopy(result.bytes_, address.bytes, Ipv6ByteCount);
    return result;
}

NetAddress NetAddress::Ipv4Loopback(uint16 port) noexcept {
    return Ipv4(Ipv4Bytes{{Ipv4LoopbackPrefix, 0, 0, 1}}, port);
}

NetAddress NetAddress::Ipv6Loopback(uint16 port) noexcept {
    Ipv6Bytes address;
    address.bytes[Ipv6ByteCount - 1] = 1;
    return Ipv6(address, port);
}

NetAddress NetAddress::Memory(uint32 node) noexcept {
    NetAddress result;
    if (node != 0) {
        result.kind_ = NetAddressKind::Memory;
        result.number_ = node;
    }

    return result;
}

Result<NetAddress> NetAddress::TryProvider(uint32 provider, Span<const uint8> identifier) noexcept {
    if (identifier.IsEmpty() || identifier.Size() > MaxProviderBytes) {
        return Result<NetAddress>::Failure(ErrorCode::InvalidArgument);
    }

    NetAddress result;
    result.kind_ = NetAddressKind::Provider;
    result.byteCount_ = static_cast<uint8>(identifier.Size());
    result.number_ = provider;
    platform::MemoryCopy(result.bytes_, identifier.Data(), identifier.Size());
    return Result<NetAddress>::Success(result);
}

Result<NetAddress> NetAddress::TryParse(StringView text, uint16 defaultPort) noexcept {
    const auto invalid = []() noexcept {
        return Result<NetAddress>::Failure(ErrorCode::InvalidArgument);
    };

    const bool bracketed = !text.IsEmpty() && text.Data()[0] == '[';
    const usize close = bracketed ? text.Find("]") : 0;
    if (close == StringView::NotFound) {
        return invalid();
    }

    const usize hostBegin = bracketed ? 1 : 0;
    const usize hostSearch = bracketed ? close + 1 : text.Find(":");
    const usize hostLimit = hostSearch == StringView::NotFound ? text.ByteCount() : hostSearch;
    const StringView rest = text.SliceBytes(hostLimit, text.ByteCount() - hostLimit);
    uint16 port = defaultPort;
    if (!rest.IsEmpty() &&
        (rest.Data()[0] != ':' || !TryParsePort(rest.SliceBytes(1, rest.ByteCount() - 1), port))) {
        return invalid();
    }

    if (port == 0) {
        return invalid();
    }

    if (!bracketed) {
        const auto address = TryParseIpv4Text(text.SliceBytes(0, hostLimit));
        return address ? Result<NetAddress>::Success(Ipv4(address.Value(), port)) : invalid();
    }

    StringView host = text.SliceBytes(hostBegin, close - hostBegin);
    uint32 scope = 0;
    if (const usize mark = host.Find("%"); mark != StringView::NotFound) {
        const StringView digits = host.SliceBytes(mark + 1, host.ByteCount() - mark - 1);
        const auto number = TryParseUInt32(digits);
        if (!number || digits.Data()[0] == '+') {
            return invalid();
        }

        scope = number.Value();
        host = host.SliceBytes(0, mark);
    }

    const auto address = TryParseIpv6Text(host);
    return address ? Result<NetAddress>::Success(Ipv6(address.Value(), port, scope)) : invalid();
}

NetAddress NetAddress::WithPort(uint16 port) const noexcept {
    NetAddress result = *this;
    if (IsIp()) {
        result.port_ = port;
    }

    return result;
}

bool NetAddress::IsLoopback() const noexcept {
    switch (kind_) {
    case NetAddressKind::Ipv4:
        return bytes_[0] == Ipv4LoopbackPrefix;
    case NetAddressKind::Ipv6:
        return *this == Ipv6Loopback(port_);
    case NetAddressKind::Memory:
        return true;
    case NetAddressKind::None:
    case NetAddressKind::Provider:
        break;
    }

    return false;
}

Result<void> NetAddress::AppendText(StringBuilderBase& out, NetAddressText style) const noexcept {
    const bool masked = style == NetAddressText::Masked;
    switch (kind_) {
    case NetAddressKind::None:
        out.Append("none");
        break;
    case NetAddressKind::Ipv4:
        out.AppendFormat("{}.{}.{}.", bytes_[0], bytes_[1], bytes_[2]);
        if (masked) {
            out.Append("x");
        } else {
            out.AppendFormat("{}", bytes_[3]);
        }

        out.AppendFormat(":{}", port_);
        break;
    case NetAddressKind::Ipv6:
        out.Append("[");
        if (masked) {
            for (usize index = 0; index < MaskedIpv6Pieces; ++index) {
                out.AppendFormat("{:x}:", Ipv6Piece(bytes_, index));
            }

            out.Append(":x");
        } else {
            AppendIpv6(out, bytes_);
        }

        if (number_ != 0) {
            out.AppendFormat("%{}", number_);
        }

        out.AppendFormat("]:{}", port_);
        break;
    case NetAddressKind::Memory:
        out.AppendFormat("memory:{}", number_);
        break;
    case NetAddressKind::Provider: {
        out.AppendFormat("provider{}:", number_);
        const usize shown =
            masked && byteCount_ > MaskedProviderBytes ? MaskedProviderBytes : byteCount_;
        for (usize index = 0; index < shown; ++index) {
            out.AppendFormat("{:02x}", bytes_[index]);
        }

        if (shown < byteCount_) {
            out.Append("...");
        }

        break;
    }
    }

    return out.Status();
}

bool operator==(const NetAddress& left, const NetAddress& right) noexcept {
    return left.kind_ == right.kind_ && left.byteCount_ == right.byteCount_ &&
           left.port_ == right.port_ && left.number_ == right.number_ &&
           platform::MemoryEquals(left.bytes_, right.bytes_, left.byteCount_);
}

uint64 HashNetAddress(HashSeed seed, const NetAddress& address) noexcept {
    // 길이가 제각각인 provider 식별자까지 같은 경로로 다룬다. 짧은 주소는 word 네 개면 끝난다.
    constexpr usize HeaderWords = 1;
    constexpr usize MaxWords = HeaderWords + NetAddress::MaxProviderBytes / sizeof(uint64);
    const Span<const uint8> bytes = address.Bytes();
    uint64 words[MaxWords] = {};
    words[0] = static_cast<uint64>(address.Kind()) | uint64{bytes.Size()} << 8 |
               uint64{address.Port()} << 16 | uint64{address.Number()} << 32;
    platform::MemoryCopy(words + HeaderWords, bytes.Data(), bytes.Size());
    const usize used = HeaderWords + (bytes.Size() + sizeof(uint64) - 1) / sizeof(uint64);
    return SipHash24Words(seed, words, used);
}

} // namespace rocks::net
