#include <Core/Memory/SystemAllocator.h>
#include <HttpRequest/HttpHeaders.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::http;

TEST(HttpRequest_HeadersPreserveDuplicatesAndOpaqueValues) {
    SystemAllocator allocator;
    HttpHeaders headers(allocator);
    constexpr uint8 first[] = {'a', '=', '1'};
    constexpr uint8 second[] = {'b', '=', '2', 0x80, 0xff};
    REQUIRE(headers.TryAdd("Set-Cookie", first));
    REQUIRE(headers.TryAdd("set-cookie", second));

    CHECK(headers.Count() == 2);
    CHECK(headers.FindFirst("SET-COOKIE") == headers.At(0));
    REQUIRE(headers.At(1));
    CHECK(headers.At(1)->value.Size() == sizeof(second));
    CHECK(headers.At(1)->value[3] == 0x80);
    CHECK(headers.At(1)->value[4] == 0xff);
    CHECK(headers.At(2) == nullptr);
}

TEST(HttpRequest_HeadersRejectInvalidFieldsAndPreserveState) {
    SystemAllocator allocator;
    HttpHeaders headers(
        allocator, {.maxFields = 2, .maxNameBytes = 16, .maxValueBytes = 8, .maxTotalBytes = 24});
    constexpr uint8 valid[] = {'v'};
    constexpr uint8 injection[] = {'a', '\r', '\n', 'b'};
    constexpr uint8 nullByte[] = {0};
    REQUIRE(headers.TryAdd("X-Test", valid));
    CHECK(!headers.TryAdd("", valid));
    CHECK(!headers.TryAdd("X Test", valid));
    CHECK(!headers.TryAdd("X:Test", valid));
    CHECK(!headers.TryAdd("X-Test", injection));
    CHECK(!headers.TryAdd("X-Test", nullByte));
    CHECK(headers.Count() == 1);
    CHECK(headers.TotalBytes() == 7);
    REQUIRE(headers.TryAdd("x", valid));
    CHECK(!headers.TryAdd("y", valid));
    CHECK(headers.Count() == 2);
}

TEST(HttpRequest_HeaderAllocationFailureDoesNotMutateCollection) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    HttpHeaders headers(allocator);
    constexpr uint8 value[] = {'a', 'b'};
    REQUIRE(headers.TryAdd("Before", value));

    allocator.FailOnAttempt(1);
    auto result = headers.TryAdd("After", value);
    CHECK(!result);
    CHECK(result.Error() == ErrorCode::OutOfMemory);
    CHECK(headers.Count() == 1);
    CHECK(headers.FindFirst("Before") == headers.At(0));
    CHECK(headers.FindFirst("After") == nullptr);
    CHECK(headers.TotalBytes() == 8);
}

TEST(HttpRequest_HeaderAllocationFailuresAndRecovery) {
    SystemAllocator system;
    constexpr uint8 value[] = {'a', 'b'};
    for (uint64 attempt = 1; attempt <= 3; ++attempt) {
        test::NFailAllocator allocator(system);
        HttpHeaders headers(allocator);
        allocator.FailOnAttempt(attempt);
        auto result = headers.TryAdd("Field", value);
        CHECK(!result);
        CHECK(result.Error() == ErrorCode::OutOfMemory);
        CHECK(headers.Count() == 0);
        CHECK(headers.TotalBytes() == 0);

        allocator.DisableFailure();
        REQUIRE(headers.TryAdd("Field", value));
        CHECK(headers.Count() == 1);
    }
}

TEST(HttpRequest_HeaderLimitsAndMovePreserveInvariants) {
    SystemAllocator allocator;
    constexpr uint8 value[] = {'a', 'b'};
    HttpHeaders headers(
        allocator, {.maxFields = 2, .maxNameBytes = 3, .maxValueBytes = 2, .maxTotalBytes = 5});
    REQUIRE(headers.TryAdd("abc", value));
    CHECK(headers.TotalBytes() == 5);
    CHECK(!headers.TryAdd("a", {}));

    HttpHeaders moved(Move(headers));
    CHECK(moved.Count() == 1);
    CHECK(moved.TotalBytes() == 5);
    CHECK(headers.Count() == 0);
    CHECK(headers.TotalBytes() == 0);
    REQUIRE(headers.TryAdd("a", {}));

    HttpHeaders limits(
        allocator, {.maxFields = 2, .maxNameBytes = 3, .maxValueBytes = 2, .maxTotalBytes = 10});
    CHECK(!limits.TryAdd("abcd", value));
    constexpr uint8 large[] = {'a', 'b', 'c'};
    CHECK(!limits.TryAdd("abc", large));
    REQUIRE(limits.TryAdd("abc", value));
}

TEST(HttpRequest_HeaderTokensAndControlBytes) {
    SystemAllocator allocator;
    HttpHeaders headers(allocator);
    constexpr uint8 tab[] = {'a', '\t', 'b'};
    REQUIRE(headers.TryAdd("!#$%&'*+-.^_`|~09AZaz", tab));

    for (uint8 c = 0; c < 32; ++c) {
        if (c != '\t') {
            CHECK(!headers.TryAdd("X", {&c, 1}));
        }
    }

    const uint8 del = 127;
    CHECK(!headers.TryAdd("X", {&del, 1}));
    CHECK(!headers.TryAdd("é", tab));
}

TEST(HttpRequest_HeaderGrowthFailurePreservesExistingFields) {
    SystemAllocator system;
    constexpr uint8 value[] = {'a'};
    bool growthFailureObserved = false;
    for (usize count = 1; count <= 64 && !growthFailureObserved; ++count) {
        test::NFailAllocator allocator(system);
        HttpHeaders headers(allocator);
        for (usize index = 0; index < count; ++index) {
            REQUIRE(headers.TryAdd("X", value));
        }

        const HttpHeader* first = headers.At(0);
        allocator.FailOnAttempt(3);
        auto result = headers.TryAdd("Y", value);
        if (!result) {
            CHECK(result.Error() == ErrorCode::OutOfMemory);
            CHECK(headers.Count() == count);
            CHECK(headers.TotalBytes() == count * 2);
            CHECK(headers.At(0) == first);
            CHECK(headers.At(0)->value[0] == 'a');
            allocator.DisableFailure();
            REQUIRE(headers.TryAdd("Y", value));
            growthFailureObserved = true;
        }
    }

    CHECK(growthFailureObserved);
}

TEST(HttpRequest_HeaderZeroLimitsRejectWithoutMutation) {
    SystemAllocator allocator;
    constexpr uint8 value[] = {'a'};
    HttpHeaders noFields(allocator, {.maxFields = 0});
    HttpHeaders noNames(allocator, {.maxNameBytes = 0});
    HttpHeaders noValues(allocator, {.maxValueBytes = 0});
    HttpHeaders noBytes(allocator, {.maxTotalBytes = 0});
    CHECK(!noFields.TryAdd("X", {}));
    CHECK(!noNames.TryAdd("X", {}));
    CHECK(!noValues.TryAdd("X", value));
    CHECK(!noBytes.TryAdd("X", {}));
    CHECK(noFields.Count() == 0);
    CHECK(noNames.Count() == 0);
    CHECK(noValues.Count() == 0);
    CHECK(noBytes.Count() == 0);
}
