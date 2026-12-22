#include <TestSupport/Test.h>
#include <NetTransport/NetPrefixLimiter.h>

namespace rocks::net::test {
namespace net_prefix_limiter_tests_file {
namespace {

constexpr uint64 LimiterSecond = 1'000'000'000;

NetAddress Parsed(StringView text) noexcept {
    auto address = NetAddress::TryParse(text);
    CHECK(address);
    return address ? address.Value() : NetAddress();
}

} // namespace

TEST(NetTokenBucket_RefillsWithTime) {
    NetTokenBucket bucket;
    uint64 nowNs = LimiterSecond;
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(bucket.Take(nowNs, 2, 4));
    }

    CHECK(!bucket.Take(nowNs, 2, 4));
    nowNs += LimiterSecond / 2;
    CHECK(bucket.Take(nowNs, 2, 4) && !bucket.Take(nowNs, 2, 4));
    // 시각이 뒤로 가도 몫이 늘지 않는다.
    CHECK(!bucket.Take(LimiterSecond, 2, 4));
    // 오래 쉬어도 burst까지만 찬다.
    nowNs += 100 * LimiterSecond;
    uint32 taken = 0;
    while (taken < 10 && bucket.Take(nowNs, 2, 4)) {
        ++taken;
    }

    CHECK(taken == 4);
}

TEST(NetPrefixLimiter_CountsPrefixesApart) {
    NetPrefixLimiter limiter;
    CHECK(limiter.TryInitialize(0, 1).Error() == ErrorCode::InvalidArgument);
    CHECK(limiter.TryInitialize(1, 0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(limiter.TryInitialize(1, 2));
    // 포트와 IPv6의 뒤 64 bit는 같은 상대가 바꿀 수 있으므로 함께 센다.
    CHECK(limiter.Take(Parsed("203.0.113.7:1000"), LimiterSecond));
    CHECK(limiter.Take(Parsed("203.0.113.7:2000"), LimiterSecond));
    CHECK(!limiter.Take(Parsed("203.0.113.7:3000"), LimiterSecond));
    // 자리가 겹치지 않도록 새것으로 본다.
    NetPrefixLimiter other;
    REQUIRE(other.TryInitialize(1, 2));
    CHECK(other.Take(Parsed("[2001:db8:1:2::1]:1"), LimiterSecond));
    CHECK(other.Take(Parsed("[2001:db8:1:2:ffff::9]:1"), LimiterSecond));
    CHECK(!other.Take(Parsed("[2001:db8:1:2:1:2:3:4]:1"), LimiterSecond));
    // link-local은 LAN의 모두가 fe80::/64를 쓰므로 주소 전체로 가른다.
    uint32 linkLocal = 0;
    for (uint32 host = 1; host <= 100; ++host) {
        Ipv6Bytes bytes = {};
        bytes.bytes[0] = 0xFE;
        bytes.bytes[1] = 0x80;
        bytes.bytes[15] = static_cast<uint8>(host);
        linkLocal += other.Take(NetAddress::Ipv6(bytes, 1, 3), LimiterSecond) ? 1 : 0;
    }

    CHECK(linkLocal >= 95);
    // 자리는 난수로 정해지므로 드물게 겹친다. 여럿 가운데 대부분은 자기 몫이 있다.
    uint32 allowed = 0;
    for (uint32 node = 1; node <= 100; ++node) {
        allowed += limiter.Take(NetAddress::Memory(node), LimiterSecond) ? 1 : 0;
    }

    CHECK(allowed >= 95);
}

} // namespace net_prefix_limiter_tests_file
} // namespace rocks::net::test
