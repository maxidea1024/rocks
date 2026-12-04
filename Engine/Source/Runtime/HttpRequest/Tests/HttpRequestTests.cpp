#include <Core/Memory/SystemAllocator.h>
#include <HttpRequest/HttpRequest.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::http;

TEST(HttpRequest_RequestOwnsAndValidatesValues) {
    SystemAllocator allocator;
    HttpRequest request(allocator, {.maxUrlBytes = 64, .maxMethodBytes = 8, .maxBodyBytes = 4});
    CHECK(request.Method() == "GET");
    REQUIRE(request.TrySetUrl("https://example.test/image"));
    REQUIRE(request.TrySetMethod("PATCH"));
    constexpr uint8 bytes[] = {0, 1, 2, 0xff};
    REQUIRE(request.TrySetBody(bytes));
    REQUIRE(request.Headers().TryAdd("Content-Type", {}));

    CHECK(request.Url() == "https://example.test/image");
    CHECK(request.Method() == "PATCH");
    REQUIRE(request.Body().Size() == 4);
    CHECK(request.Body()[0] == 0);
    CHECK(request.Body()[3] == 0xff);
    CHECK(request.Headers().Count() == 1);

    CHECK(!request.TrySetUrl("file:///secret"));
    CHECK(!request.TrySetUrl("http://"));
    CHECK(!request.TrySetUrl("https://host/path\nHeader"));
    constexpr char embeddedNull[] = {'h', 't', 't', 'p', ':', '/', '/', 'a', 0, 'b'};
    CHECK(!request.TrySetUrl(StringView(embeddedNull, sizeof(embeddedNull))));
    CHECK(!request.TrySetMethod(""));
    auto invalidMethod = request.TrySetMethod("BAD X");
    CHECK(!invalidMethod);
    CHECK(invalidMethod.Error() == ErrorCode::InvalidArgument);
    auto longMethod = request.TrySetMethod("ABCDEFGHI");
    CHECK(!longMethod);
    CHECK(longMethod.Error() == ErrorCode::CapacityExceeded);
    constexpr uint8 tooLarge[] = {0, 1, 2, 3, 4};
    CHECK(!request.TrySetBody(tooLarge));
    CHECK(request.Url() == "https://example.test/image");
    CHECK(request.Method() == "PATCH");
    CHECK(request.Body().Size() == 4);
}

TEST(HttpRequest_UrlEscapesSpacesAndUtf8WithoutDoubleEncoding) {
    SystemAllocator allocator;
    HttpRequest request(allocator);
    REQUIRE(request.TrySetUrl("https://example.test/Orion and/%EB%8B%AC/달?q=a+b c&v=%2f#x y"));
    CHECK(request.Url() ==
          "https://example.test/Orion%20and/%EB%8B%AC/%EB%8B%AC?q=a+b%20c&v=%2f#x%20y");
    REQUIRE(request.TrySetUrl(request.Url()));
    CHECK(!request.TrySetUrl("http://bad host/image.jpg"));
    CHECK(!request.TrySetUrl("http://host/bad\tname"));
    CHECK(!request.TrySetUrl("http://host/bad \xff"));

    constexpr StringView wire = "http://host/a%20b";
    HttpRequest limited(allocator, {.maxUrlBytes = wire.ByteCount()});
    REQUIRE(limited.TrySetUrl("http://host/a b"));
    CHECK(limited.TrySetUrl("http://host/a  b").Error() == ErrorCode::CapacityExceeded);
    CHECK(limited.Url() == wire);
}

TEST(HttpRequest_RequestBodyFailureAndSelfViewPreserveState) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    HttpRequest request(allocator);
    constexpr uint8 bytes[] = {1, 2, 3};
    REQUIRE(request.TrySetBody(bytes));

    allocator.FailOnAttempt(1);
    auto failed = request.TrySetBody(bytes);
    CHECK(!failed);
    CHECK(failed.Error() == ErrorCode::OutOfMemory);
    REQUIRE(request.Body().Size() == 3);
    CHECK(request.Body()[0] == 1);
    CHECK(request.Body()[2] == 3);

    allocator.DisableFailure();
    REQUIRE(request.TrySetBody(request.Body().Slice(1, 2)));
    REQUIRE(request.Body().Size() == 2);
    CHECK(request.Body()[0] == 2);
    CHECK(request.Body()[1] == 3);
}
