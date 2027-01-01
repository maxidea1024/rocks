#include <TestSupport/Test.h>
#include <NetBase/NetAddress.h>

namespace rocks::net::test {
namespace net_address_tests_file {
namespace {

struct AddressText {
    explicit AddressText(const NetAddress& address,
                         NetAddressText style = NetAddressText::Full) noexcept {
        ok = address.AppendText(builder, style).IsOk() && !builder.Truncated();
    }

    bool operator==(const char* expected) const noexcept {
        return ok && builder.View() == StringView(expected);
    }

    char buffer[128];
    FixedStringBuilder builder{Span<char>(buffer)};
    bool ok = false;
};

bool TryRejects(Span<const uint8> identifier) noexcept {
    return NetAddress::TryProvider(2, identifier).Error() == ErrorCode::InvalidArgument;
}

} // namespace

TEST(NetAddress_ParsesAndPrints) {
    const char* samples[] = {"203.0.113.7:7777",
                             "[2001:db8::1]:7777",
                             "[::1]:1",
                             "[fe80::1%3]:65535",
                             "[1:0:0:2::3]:80",
                             "[1:0:2:3:4:5:6:7]:80",
                             "[2001:db8:1:2::]:80",
                             "[::]:80"};
    for (const char* text : samples) {
        auto address = NetAddress::TryParse(text);
        REQUIRE(address);
        CHECK(AddressText(address.Value()) == text);
    }

    auto fallback = NetAddress::TryParse("10.0.0.1", 5000);
    REQUIRE(fallback);
    CHECK(AddressText(fallback.Value()) == "10.0.0.1:5000");
    auto bracketed = NetAddress::TryParse("[::1]", 5000);
    REQUIRE(bracketed);
    CHECK(bracketed.Value() == NetAddress::Ipv6Loopback(5000));
}

TEST(NetAddress_RejectsBadText) {
    const char* bad[] = {"",
                         "1.2.3.4",
                         "1.2.3.4:",
                         "1.2.3.4:0",
                         "1.2.3.4:65536",
                         "::1:80",
                         "[::1]",
                         "[::1]80",
                         "[::1:80",
                         "[::1%]:80",
                         "[::1%+1]:80",
                         "example.com:80",
                         "1.2.3.4:+80",
                         "[1.2.3.4]:80",
                         "1.2.3.4:80 ",
                         "[]:80",
                         ":80"};
    for (const char* text : bad) {
        CHECK(NetAddress::TryParse(text).Error() == ErrorCode::InvalidArgument);
    }
}

TEST(NetAddress_MappedIpv4BecomesIpv4) {
    auto mapped = NetAddress::TryParse("[::ffff:203.0.113.7]:7777");
    auto plain = NetAddress::TryParse("203.0.113.7:7777");
    REQUIRE(mapped && plain);
    CHECK(mapped.Value().Kind() == NetAddressKind::Ipv4);
    CHECK(mapped.Value() == plain.Value());
    const SeededHash<NetAddress> hash(HashSeed{1, 2});
    CHECK(hash(mapped.Value()) == hash(plain.Value()));
}

TEST(NetAddress_MaskHidesTheHost) {
    auto v4 = NetAddress::TryParse("203.0.113.7:7777");
    auto v6 = NetAddress::TryParse("[2001:db8:1:2:3:4:5:6]:7777");
    REQUIRE(v4 && v6);
    CHECK(AddressText(v4.Value(), NetAddressText::Masked) == "203.0.113.x:7777");
    CHECK(AddressText(v6.Value(), NetAddressText::Masked) == "[2001:db8:1::x]:7777");

    char buffer[64];
    FixedStringBuilder text{Span<char>(buffer)};
    text.AppendFormat("{:masked} {}", v4.Value(), NetAddress::Memory(3));
    CHECK(text.Status() && text.View() == StringView("203.0.113.x:7777 memory:3"));
}

TEST(NetAddress_ComparesEveryPart) {
    const NetAddress first = NetAddress::Ipv4Loopback(1);
    CHECK(first == NetAddress::Ipv4Loopback(1));
    CHECK(!(first == NetAddress::Ipv4Loopback(2)) &&
          first.WithPort(2) == NetAddress::Ipv4Loopback(2));
    auto scoped = NetAddress::TryParse("[fe80::1%3]:1");
    auto other = NetAddress::TryParse("[fe80::1%4]:1");
    REQUIRE(scoped && other);
    CHECK(!(scoped.Value() == other.Value()));
    CHECK(NetAddress::Memory(0) == NetAddress() && !NetAddress().IsValid());
    CHECK(first.IsLoopback() && NetAddress::Ipv6Loopback(9).IsLoopback());
    CHECK(!scoped.Value().IsLoopback());
    // scope는 link-local에서만 주소의 일부다.
    auto global = NetAddress::TryParse("[2001:db8::1%3]:1");
    auto plain = NetAddress::TryParse("[2001:db8::1]:1");
    REQUIRE(global && plain);
    CHECK(global.Value() == plain.Value());

    const SeededHash<NetAddress> hash(HashSeed{1, 2});
    CHECK(hash(first) != hash(first.WithPort(2)));
    CHECK(hash(scoped.Value()) != hash(other.Value()));
}

TEST(NetAddress_ProviderKeepsOpaqueBytes) {
    uint8 identifier[NetAddress::MaxProviderBytes + 1] = {0xAB, 0xCD, 0xEF, 0x01, 0x02};
    auto address = NetAddress::TryProvider(2, Span<const uint8>(identifier, 5));
    REQUIRE(address);
    CHECK(address.Value().Bytes().Size() == 5 && address.Value().Number() == 2);
    CHECK(AddressText(address.Value()) == "provider2:abcdef0102");
    CHECK(AddressText(address.Value(), NetAddressText::Masked) == "provider2:abcdef01...");
    CHECK(TryRejects(Span<const uint8>(identifier, 0)));
    CHECK(TryRejects(Span<const uint8>(identifier)));
    // 뒤가 0인 식별자도 길이로 구분한다.
    auto longer = NetAddress::TryProvider(2, Span<const uint8>(identifier, 6));
    REQUIRE(longer);
    CHECK(!(address.Value() == longer.Value()));
}

// 회선의 양은 머리까지 센다. mapped 주소는 IPv4다.
TEST(NetAddress_WireHeadersFollowTheKind) {
    CHECK(NetWireHeaderBytes(NetAddress::Ipv4Loopback(1).Kind()) == 28);
    CHECK(NetWireHeaderBytes(NetAddress::Ipv6Loopback(1).Kind()) == 48);
    CHECK(NetWireHeaderBytes(NetAddress::Memory(1).Kind()) == 28);
    auto mapped = NetAddress::TryParse("[::ffff:10.0.0.1]:1");
    CHECK((mapped && NetWireHeaderBytes(mapped.Value().Kind()) == 28));
}

} // namespace net_address_tests_file
} // namespace rocks::net::test
