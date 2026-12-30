#include <TestSupport/Test.h>
#include <Core/Text/IpAddressText.h>
#include <Platform/Memory.h>

namespace rocks::test {
namespace ip_address_text_tests_file {
namespace {

bool SameBytes(const Ipv6Bytes& address, const uint8 (&expected)[Ipv6ByteCount]) {
    return platform::MemoryEquals(address.bytes, expected, Ipv6ByteCount);
}

} // namespace

TEST(IpAddressText_ParsesIpv4) {
    auto address = TryParseIpv4Text("203.0.113.7");
    REQUIRE(address);
    CHECK(address.Value().bytes[0] == 203 && address.Value().bytes[1] == 0);
    CHECK(address.Value().bytes[2] == 113 && address.Value().bytes[3] == 7);
    CHECK(TryParseIpv4Text("0.0.0.0"));
    CHECK(TryParseIpv4Text("255.255.255.255"));
}

TEST(IpAddressText_RejectsBadIpv4) {
    const char* bad[] = {"",         "1.2.3",      "1.2.3.4.5", "1.2.3.256", "01.2.3.4",
                         "1.2.3.4 ", " 1.2.3.4",   "1..3.4",    "1.2.3.",    ".1.2.3",
                         "a.b.c.d",  "1.2.3.0004", "-1.2.3.4",  "1.2.3.4:"};
    for (const char* text : bad) {
        CHECK(TryParseIpv4Text(text).Error() == ErrorCode::InvalidArgument);
    }
}

TEST(IpAddressText_ParsesIpv6) {
    const uint8 full[Ipv6ByteCount] = {0x20, 0x01, 0x0d, 0xb8, 0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6};
    auto parsed = TryParseIpv6Text("2001:DB8:1:2:3:4:5:6");
    REQUIRE(parsed);
    CHECK(SameBytes(parsed.Value(), full));

    const uint8 middle[Ipv6ByteCount] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                                         0,    0,    0,    0,    0, 0, 0, 1};
    auto compressed = TryParseIpv6Text("2001:db8::1");
    REQUIRE(compressed);
    CHECK(SameBytes(compressed.Value(), middle));

    const uint8 leading[Ipv6ByteCount] = {0xfe, 0x80};
    auto tail = TryParseIpv6Text("fe80::");
    REQUIRE(tail);
    CHECK(SameBytes(tail.Value(), leading));

    const uint8 mapped[Ipv6ByteCount] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 192, 0, 2, 1};
    auto dotted = TryParseIpv6Text("::ffff:192.0.2.1");
    REQUIRE(dotted);
    CHECK(SameBytes(dotted.Value(), mapped));

    const uint8 zero[Ipv6ByteCount] = {};
    auto any = TryParseIpv6Text("::");
    REQUIRE(any);
    CHECK(SameBytes(any.Value(), zero));
    CHECK(TryParseIpv6Text("1:2:3:4:5:6:7::"));
    CHECK(TryParseIpv6Text("1:2:3:4:5:6:1.2.3.4"));
}

TEST(IpAddressText_RejectsBadIpv6) {
    const char* bad[] = {"",
                         ":",
                         ":1",
                         "1:",
                         ":::",
                         "1:::2",
                         "1::2::3",
                         "1:2:3:4:5:6:7",
                         "1:2:3:4:5:6:7:8:9",
                         "1:2:3:4:5:6:7:8::",
                         "::1:2:3:4:5:6:7:8",
                         "12345::",
                         "g::",
                         "::1.2.3",
                         "::1.2.3.4:5",
                         "1:2:3:4:5:6:7:1.2.3.4",
                         "[::1]",
                         "fe80::1%3"};
    for (const char* text : bad) {
        CHECK(TryParseIpv6Text(text).Error() == ErrorCode::InvalidArgument);
    }
}

} // namespace ip_address_text_tests_file
} // namespace rocks::test
