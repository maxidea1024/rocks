#include <HttpCache/HttpCachePolicy.h>
#include <Core/Memory/SystemAllocator.h>

#include <Base/NumericLimits.h>
#include <Core/Text/StringView.h>
#include <TestSupport/Test.h>

namespace http_cache_policy_tests_file {

using namespace rocks;

// Sun, 06 Nov 1994 08:49:37 GMT.
constexpr uint64 ReceivedMs = 784111777000;

uint64 Lifetime(StringView fields, uint64 received = ReceivedMs, uint64 elapsed = 0) noexcept {
    return http::InspectCacheResponse(
               {reinterpret_cast<const uint8*>(fields.Data()), fields.ByteCount()}, received,
               elapsed)
        .freshMs;
}

TEST(HttpCachePolicy_ExplicitFreshnessAndAge) {
    constexpr StringView withMaxAge = "HTTP/1.1 200 OK\r\nDate: Sun, 06 Nov 1994 08:49:37 GMT\r\n"
                                      "CaChe-CoNtRoL: PUBLIC, MaX-AgE=60\r\nAge:\t7 \r\n\r\n";
    CHECK(Lifetime(withMaxAge, ReceivedMs + 3000, 500) == 52500);
    CHECK(Lifetime(withMaxAge, ReceivedMs + 20001, 500) == 39999);
    CHECK(Lifetime(withMaxAge, ReceivedMs + 60000) == 0);
    CHECK(Lifetime(withMaxAge, ReceivedMs - 20000, 500) == 52500);
    CHECK(Lifetime(withMaxAge, ReceivedMs, NumericLimits<uint64>::Max()) == 0);
    CHECK(Lifetime("HTTP/2 200\r\nCache-Control: max-age=1\r\n\r\n", ReceivedMs, 999) == 1);
    CHECK(Lifetime("HTTP/2 200\r\nCache-Control: max-age=1\r\n\r\n", ReceivedMs, 1000) == 0);
    CHECK(Lifetime("HTTP/3 200\r\nCache-Control: public\r\nCache-Control: max-age=2\r\n\r\n") ==
          2000);
}

TEST(HttpCachePolicy_ExpiresAndPrecedence) {
    constexpr StringView expires = "HTTP/1.0 200 OK\r\nDate: Sun, 06 Nov 1994 08:49:37 GMT\r\n"
                                   "Expires: Sun, 06 Nov 1994 08:50:37 GMT\r\n\r\n";
    CHECK(Lifetime(expires) == 60000);
    CHECK(Lifetime(expires, ReceivedMs + 3100) == 56900);
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nExpires: Sun, 06 Nov 1994 08:50:37 GMT\r\n\r\n",
                   ReceivedMs + 200) == 59800);
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nExpires: Sun, 06 Nov 1994 08:50:37 GMT\r\n"
                   "Cache-Control: max-age=10\r\n\r\n") == 10000);
    // s-maxage는 공유 캐시 전용이라 이 비공유 캐시는 무시한다(RFC 9111 5.2.2.10).
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nCache-Control: max-age=30, s-maxage=3\r\n\r\n") == 30000);
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nCache-Control: max-age=3, s-maxage=30\r\n\r\n") == 3000);
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nCache-Control: s-maxage=30\r\n\r\n") == 0);
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nETag: \"tag\"\r\n\r\n") == 0);
}

// 무효한 Expires는 과거로 보고 저장은 막지 않는다. max-age가 있으면 Expires를 무시한다(RFC
// 9111 5.3). Pragma: no-cache는 Cache-Control이 없을 때만 no-cache다(5.4).
TEST(HttpCachePolicy_InvalidExpiresAndPragma) {
    const auto inspect = [](StringView fields) noexcept {
        return http::InspectCacheResponse(
            {reinterpret_cast<const uint8*>(fields.Data()), fields.ByteCount()}, ReceivedMs, 0);
    };
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nExpires: 0\r\n\r\n") == 60000);
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nExpires: -1\r\n\r\n") == 60000);
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nExpires: Thu, 29 Feb 2023 "
                   "08:49:37 GMT\r\n\r\n") == 60000);
    const auto expired = inspect("HTTP/1.1 200 OK\r\nExpires: 0\r\nETag: \"v\"\r\n\r\n");
    CHECK(expired.storable && expired.freshMs == 0 && expired.etag == "\"v\"");
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nPragma: no-cache\r\n\r\n") ==
          60000);
    const auto legacy =
        inspect("HTTP/1.0 200 OK\r\nDate: Sun, 06 Nov 1994 08:49:37 GMT\r\n"
                "Expires: Sun, 06 Nov 1994 08:50:37 GMT\r\nPragma: no-cache\r\n\r\n");
    CHECK(legacy.storable && legacy.freshMs == 0);

    // 저장 헤더와 validator 없는 304 병합 뒤에도 Pragma: no-cache가 남아 계속
    // 재검증한다(Cache-Control 없음).
    SystemAllocator allocator;
    Array<uint8> stored(allocator);
    constexpr StringView pragma = "HTTP/1.0 200 OK\r\nDate: Sun, 06 Nov 1994 08:49:37 GMT\r\n"
                                  "Expires: Sun, 06 Nov 1994 09:49:37 GMT\r\nETag: \"p\"\r\n"
                                  "Pragma: no-cache\r\n\r\n";
    REQUIRE(http::MakeStoredCacheHeaders(
        {reinterpret_cast<const uint8*>(pragma.Data()), pragma.ByteCount()}, stored));
    CHECK(http::InspectCacheResponse(stored.View(), ReceivedMs, 0).freshMs == 0);
    constexpr StringView bare = "HTTP/1.1 304 Not Modified\r\n\r\n";
    REQUIRE(http::MergeValidatedCacheHeaders(
        stored.View(), {reinterpret_cast<const uint8*>(bare.Data()), bare.ByteCount()}, stored));
    const auto merged = http::InspectCacheResponse(stored.View(), ReceivedMs, 0);
    CHECK(merged.storable && merged.freshMs == 0);
}

TEST(HttpCachePolicy_UnsafeOrAmbiguousResponsesAreNotReused) {
    constexpr StringView rejected[] = {
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60, no-cache\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60, no-store\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60, PRIVATE=\"Accept,Cookie\"\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nVary: Authorization\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nSet-Cookie: user=1\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nContent-Range: bytes 0-9/20\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=1, max-age=2\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=1\r\nCache-Control: max-age=1\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=1\r\nAge: 0\r\nAge: 0\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=1\r\nAge: -1\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=+1\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=18446744073709551615\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nDate: not-a-date\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nDate: Mon, 06 Nov 1994 08:49:37 "
        "GMT\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nDate: Sun, 06 Nov 1994 08:49:37 GMT\r\n"
        "Date: Sun, 06 Nov 1994 08:49:37 GMT\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\n no-store\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nCache-Control : no-store\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\n\r\nCache-Control: no-store\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nTrailer: ETag\r\n\r\n",
        "HTTP/1.1 206 Partial Content\r\nCache-Control: max-age=60\r\n\r\n",
        "HTTP/1.1 304 Not Modified\r\nCache-Control: max-age=60\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\n",
    };
    for (StringView headers : rejected) {
        CHECK(Lifetime(headers) == 0);
    }
}

TEST(HttpCachePolicy_InformationalBlocksCannotSupplyFinalPolicy) {
    CHECK(Lifetime("HTTP/1.1 103 Early Hints\r\nCache-Control: max-age=99\r\n\r\n"
                   "HTTP/1.1 200 OK\r\n\r\n") == 0);
    CHECK(Lifetime("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 103 Early Hints\r\nCache-Control: "
                   "no-store\r\n\r\n"
                   "HTTP/1.1 200 OK\r\nCache-Control: max-age=1\r\n\r\n") == 1000);
    CHECK(Lifetime("HTTP/1.1 101 Switching Protocols\r\n\r\n"
                   "HTTP/1.1 200 OK\r\nCache-Control: max-age=1\r\n\r\n") == 0);
    CHECK(Lifetime("HTTP/1.1 200 OK\r\nCache-Control: max-age=30\r\n\r\n"
                   "HTTP/1.1 200 OK\r\nCache-Control: no-store\r\n\r\n") == 0);
}

Span<const uint8> Bytes(StringView text) noexcept {
    return {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()};
}

StringView TextOf(const Array<uint8>& bytes) noexcept {
    return {reinterpret_cast<const char*>(bytes.Data()), bytes.Size()};
}

TEST(HttpCachePolicy_ValidatorsAndStoragePermissions) {
    constexpr StringView weak =
        "HTTP/1.1 200 OK\r\nCache-Control: no-cache, max-age=300\r\n"
        "ETag: W/\"release,4\"\r\nLast-Modified: Sun, 06 Nov 1994 08:49:37 GMT\r\n\r\n";
    auto entry = http::InspectCacheResponse(Bytes(weak), ReceivedMs, 0);
    CHECK(entry.storable && entry.freshMs == 0);
    CHECK(entry.etag == "W/\"release,4\"" && entry.lastModified == "Sun, 06 Nov 1994 08:49:37 GMT");

    auto emptyTag =
        http::InspectCacheResponse(Bytes("HTTP/1.1 200 OK\r\nETag: \"\"\r\n\r\n"), ReceivedMs, 0);
    CHECK(emptyTag.storable && emptyTag.etag == "\"\"" && emptyTag.freshMs == 0);
    constexpr StringView denied[] = {
        "HTTP/1.1 200 OK\r\nETag: \"a\"\r\nCache-Control: no-store\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: \"a\"\r\nCache-Control: private\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: \"a\"\r\nVary: *\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: \"a\"\r\nSet-Cookie: token=x\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: \"a\"\r\nConnection: ETag\r\n\r\n",
        "HTTP/1.1 200 OK\r\nCache-Control: max-age=60\r\nETag: a\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: w/\"a\"\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: \"a\", \"b\"\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: \"a b\"\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: \"a\rX\"\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: \"a\"\r\nETag: \"a\"\r\n\r\n",
        "HTTP/1.1 200 OK\r\nLast-Modified: nope\r\n\r\n",
        "HTTP/1.1 200 OK\r\nETag: \"a\"\r\nContent-Type: text/plain\r\nContent-Type: "
        "image/png\r\n\r\n"};
    for (StringView response : denied) {
        const auto bad = http::InspectCacheResponse(Bytes(response), ReceivedMs, 0);
        CHECK(!bad.storable && bad.etag.IsEmpty() && bad.freshMs == 0);
    }
}

TEST(HttpCachePolicy_EntityTagLengthBoundary) {
    SystemAllocator allocator;
    Array<uint8> raw(allocator);
    REQUIRE(raw.TryAppend(Bytes("HTTP/1.1 200 OK\r\nETag: \"")));
    constexpr usize quotedLimit = 1024;
    for (usize i = 0; i < quotedLimit - 2; ++i) {
        REQUIRE(raw.TryPushBack('x'));
    }

    const usize endOfTag = raw.Size();
    REQUIRE(raw.TryAppend(Bytes("\"\r\n\r\n")));
    CHECK(http::InspectCacheResponse(raw.View(), ReceivedMs, 0).etag.ByteCount() == quotedLimit);
    REQUIRE(raw.TryEmplaceAt(endOfTag, 'x'));
    CHECK(!http::InspectCacheResponse(raw.View(), ReceivedMs, 0).storable);
}

TEST(HttpCachePolicy_VaryUsesOnlyKeyedRequestFields) {
    constexpr StringView allowed = "HTTP/1.1 200 OK\r\nCache-Control: max-age=5\r\n"
                                   "Vary: ACCEPT, aCcEpT-LaNgUaGe\r\n\r\n";
    CHECK(http::InspectCacheResponse(Bytes(allowed), ReceivedMs, 0).freshMs == 5000);
    constexpr StringView mixed = "HTTP/1.1 200 OK\r\nCache-Control: max-age=5\r\n"
                                 "Vary: Accept-Language\r\nVary: Accept-Encoding\r\n\r\n";
    CHECK(!http::InspectCacheResponse(Bytes(mixed), ReceivedMs, 0).storable);
}

TEST(HttpCachePolicy_FilteredStorageAndConditionalUpdates) {
    SystemAllocator allocator;
    Array<uint8> headers(allocator);
    constexpr StringView response =
        "HTTP/1.1 103 Early Hints\r\nLink: secret\r\n\r\nHTTP/1.1 200 OK\r\n"
        "ETag: \"version\"\r\nContent-Type: image/png\r\nContent-Language: en\r\n"
        "Cache-Control: public\r\nCache-Control: max-age=300\r\nAge: 5\r\n"
        "Date: Sun, 06 Nov 1994 08:49:37 GMT\r\nContent-Length: 100\r\n"
        "Link: https://example.org/path?token=secret\r\nX-Private: secret\r\n\r\n";
    REQUIRE(http::MakeStoredCacheHeaders(Bytes(response), headers));
    CHECK(!TextOf(headers).Contains("secret") && !TextOf(headers).Contains("Content-Length"));
    auto old = http::InspectCacheResponse(headers.View(), ReceivedMs, 1000);
    CHECK(old.storable && old.freshMs == 294000);
    constexpr StringView update = "HTTP/1.1 304 Not Modified\r\nETag: W/\"version\"\r\n"
                                  "Cache-Control: max-age=60\r\nContent-Language: ko\r\n"
                                  "Content-Length: 0\r\nX-Debug: secret\r\n\r\n";
    REQUIRE(http::MergeValidatedCacheHeaders(headers.View(), Bytes(update), headers));
    const auto now = http::InspectCacheResponse(headers.View(), ReceivedMs + 999000, 1000);
    CHECK(now.storable && now.etag == "W/\"version\"" && now.freshMs == 59000);
    CHECK(TextOf(headers).Contains("Content-Type: image/png") &&
          TextOf(headers).Contains("Content-Language: ko"));
    CHECK(!TextOf(headers).Contains("public") && !TextOf(headers).Contains("Content-Language: en"));
    CHECK(!TextOf(headers).Contains("secret") && !TextOf(headers).Contains("Content-Length"));

    constexpr StringView validateAgain = "HTTP/1.1 304 Not Modified\r\nETag: W/\"version\"\r\n"
                                         "Age: 3\r\nDate: Sun, 06 Nov 1994 08:49:37 GMT\r\n\r\n";
    REQUIRE(http::MergeValidatedCacheHeaders(headers.View(), Bytes(validateAgain), headers));
    CHECK(http::InspectCacheResponse(headers.View(), ReceivedMs, 500).freshMs == 56500);
}

TEST(HttpCachePolicy_Unsuitable304PreservesOriginal) {
    SystemAllocator allocator;
    Array<uint8> headers(allocator);
    constexpr StringView weak = "HTTP/1.1 200 OK\r\nETag: W/\"a\"\r\n\r\n";
    REQUIRE(http::MakeStoredCacheHeaders(Bytes(weak), headers));
    constexpr StringView unsuitable[] = {
        "HTTP/1.1 304 Not Modified\r\nETag: \"a\"\r\n\r\n",
        "HTTP/1.1 304 Not Modified\r\nETag: W/\"b\"\r\n\r\n",
        "HTTP/1.1 304 Not Modified\r\nETag: W/\"a\"\r\nCache-Control: no-store\r\n\r\n",
        "HTTP/1.1 304 Not Modified\r\nETag: W/\"a\"\r\nSet-Cookie: secret\r\n\r\n",
        "HTTP/1.1 304 Not Modified\r\nETag: W/\"a\"\r\nVary: Authorization\r\n\r\n",
        "HTTP/1.1 304 Not Modified\r\nETag: W/\"a\"\r\nContent-Encoding: gzip\r\n\r\n"};
    for (StringView update : unsuitable) {
        CHECK(http::MergeValidatedCacheHeaders(headers.View(), Bytes(update), headers).Error() ==
              ErrorCode::StaleHandle);
        CHECK(TextOf(headers) == weak);
    }

    // validator를 하나도 보내지 않은 304는 이 저장본에 보낸 조건부 요청의 답으로 받는다(RFC 9110
    // 15.4.5는 304에 validator를 요구하지 않는다).
    Array<uint8> bare(allocator);
    REQUIRE(http::MergeValidatedCacheHeaders(headers.View(),
                                             Bytes("HTTP/1.1 304 Not Modified\r\n\r\n"), bare));
    CHECK(http::InspectCacheResponse(bare.View(), ReceivedMs, 0).etag == "W/\"a\"");

    constexpr StringView modified =
        "HTTP/1.1 200 OK\r\nLast-Modified: Sun, 06 Nov 1994 08:49:37 GMT\r\n\r\n";
    constexpr StringView matching =
        "HTTP/1.1 304 Not Modified\r\nLast-Modified: Sun, 06 Nov 1994 08:49:37 GMT\r\n"
        "Cache-Control: no-cache\r\n\r\n";
    REQUIRE(http::MergeValidatedCacheHeaders(Bytes(modified), Bytes(matching), headers));
    const auto lm = http::InspectCacheResponse(headers.View(), ReceivedMs + 10000, 0);
    CHECK(lm.storable && lm.freshMs == 0 && lm.lastModified == "Sun, 06 Nov 1994 08:49:37 GMT");
    Array<uint8> omitted(allocator);
    REQUIRE(http::MergeValidatedCacheHeaders(
        Bytes(modified), Bytes("HTTP/1.1 304 Not Modified\r\nCache-Control: max-age=5\r\n\r\n"),
        omitted));
    CHECK(http::InspectCacheResponse(omitted.View(), ReceivedMs, 0).freshMs == 5000);
    CHECK(!http::MergeValidatedCacheHeaders(
        Bytes(modified),
        Bytes("HTTP/1.1 304 Not Modified\r\n"
              "Last-Modified: Sun, 06 Nov 1994 08:49:36 GMT\r\n\r\n"),
        headers));
}

} // namespace http_cache_policy_tests_file
