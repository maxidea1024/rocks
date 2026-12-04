#if defined(ROCKS_HTTPREQUEST_TEST_CURL)

#include <Core/Memory/SystemAllocator.h>
#include <HttpRequest/HttpClient.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

#if ROCKS_MONOLITHIC
#include <HttpRequest/Private/Win64/HttpCurlBackend.h>
#endif

#include <string.h>

namespace rocks::test {

bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
}

namespace http_curl_backend_tests_file {

using namespace rocks;
using namespace rocks::http;

#if ROCKS_MONOLITHIC
using namespace rocks::http::detail;

int HttpCurlProbe(int argc, const char* const* argv) noexcept {
    if (argc < 5) {
        return 2;
    }

    const bool post = strcmp(argv[3], "post") == 0;
    const bool limited = strcmp(argv[3], "limited") == 0;
    SystemAllocator allocator;
    HttpRequest request(allocator);
    if (!request.TrySetUrl(argv[4])) {
        return 3;
    }

    if (post) {
        constexpr uint8 payload[] = {0x41, 0, 0xff, 0x42};
        constexpr uint8 header[] = {'o', 'n', 'e'};
        if (!request.TrySetMethod("POST") || !request.TrySetBody(payload) ||
            !request.Headers().TryAdd("X-Probe", header)) {
            return 4;
        }
    }

    CurlBackend backend;
    if (!backend.Initialize()) {
        return 5;
    }

    CurlTransfer transfer(allocator, request, limited ? 2 : 1024, 4096);
    if (!transfer.Initialize(backend, 3000, 5000) || !backend.Add(transfer)) {
        return 6;
    }

    const uint64 deadline = platform::MonotonicNanoseconds() + 10'000'000'000ull;
    CurlTransfer* completed = nullptr;
    while (completed == nullptr && platform::MonotonicNanoseconds() < deadline) {
        if (!backend.Perform()) {
            (void)backend.Remove(transfer);
            return 7;
        }

        completed = backend.TakeCompleted();
        if (completed == nullptr && !backend.Wait(100)) {
            (void)backend.Remove(transfer);
            return 8;
        }
    }

    if (!backend.Remove(transfer) || completed != &transfer) {
        return 9;
    }

    if (limited) {
        return transfer.Error() == ErrorCode::CapacityExceeded ? 0 : 10;
    }

    if (transfer.Error() != ErrorCode::None || transfer.StatusCode() != 404 ||
        transfer.Body().Size() != 4 || transfer.Body()[0] != 't' || transfer.Body()[1] != 'e' ||
        transfer.Body()[2] != 's' || transfer.Body()[3] != 't') {
        return 11;
    }

    const auto raw = transfer.RawHeaders();
    const StringView rawText(reinterpret_cast<const char*>(raw.Data()), raw.Size());
    return rawText.Contains("X-Reply: yes", StringComparison::CaseSensitive) ? 0 : 12;
}

#endif

int HttpClientProbe(int argc, const char* const* argv) noexcept {
    if (argc < 5) {
        return 2;
    }

    const bool post = strcmp(argv[3], "post") == 0;
    const bool limited = strcmp(argv[3], "limited") == 0;
    SystemAllocator allocator;
    HttpClient client(allocator);
    HttpClientOptions options;
    options.maxResponseBodyBytes = limited ? 2 : 1024;
    options.maxResponseHeaderBytes = 4096;
    if (!client.Initialize(options)) {
        return 3;
    }

    HttpRequest request(allocator);
    if (!request.TrySetUrl(argv[4])) {
        return 4;
    }

    if (post) {
        constexpr uint8 payload[] = {0x41, 0, 0xff, 0x42};
        constexpr uint8 header[] = {'o', 'n', 'e'};
        if (!request.TrySetMethod("POST") || !request.TrySetBody(payload) ||
            !request.Headers().TryAdd("X-Probe", header)) {
            return 5;
        }
    }

    auto submitted = client.Submit(Move(request));
    if (!submitted) {
        return 6;
    }

    const uint64 deadline = platform::MonotonicNanoseconds() + 10'000'000'000ull;
    while (platform::MonotonicNanoseconds() < deadline) {
        auto result = client.TryTakeCompletion();
        if (!result) {
            if (result.Error() != ErrorCode::NotReady) {
                return 7;
            }

            platform::SleepFor(1);
            continue;
        }

        const HttpCompletion& response = result.Value();
        if (response.id != submitted.Value() || response.completedNs == 0 ||
            response.completedNs > platform::MonotonicNanoseconds()) {
            return 8;
        }

        if (limited) {
            return response.outcome == HttpOutcome::Failed &&
                           response.error == ErrorCode::CapacityExceeded
                       ? 0
                       : 9;
        }

        if (response.outcome != HttpOutcome::Succeeded || response.error != ErrorCode::None ||
            response.statusCode != 404 || response.body.Size() != 4 || response.body[0] != 't' ||
            response.body[1] != 'e' || response.body[2] != 's' || response.body[3] != 't') {
            return 10;
        }

        const auto raw = response.rawHeaders.View();
        const StringView rawText(reinterpret_cast<const char*>(raw.Data()), raw.Size());
        return rawText.Contains("X-Reply: yes", StringComparison::CaseSensitive) ? 0 : 11;
    }

    return 12;
}

#if ROCKS_MONOLITHIC
const bool ProbeRegistered = rocks::test::RegisterProcessProbe("http-curl", &HttpCurlProbe);
#endif
const bool ClientProbeRegistered =
    rocks::test::RegisterProcessProbe("http-client", &HttpClientProbe);

void CancelAndShutdown(void* context) noexcept {
    auto& client = *static_cast<HttpClient*>(context);
    for (uint64 id = 1; id <= 32; ++id) {
        (void)client.Cancel(id);
    }

    client.Shutdown();
}

int HttpClientShutdownProbe(int argc, const char* const* argv) noexcept {
    if (argc < 5) {
        return 2;
    }

    SystemAllocator allocator;
    HttpClient client(allocator);
    HttpClientOptions options;
    options.maxRequests = 4;
    options.maxConcurrent = 1;
    options.timeoutMs = 10'000;
    if (!client.Initialize(options)) {
        return 3;
    }

    for (uint64 id = 1; id <= 4; ++id) {
        HttpRequest request(allocator);
        if (!request.TrySetUrl(argv[3])) {
            return 4;
        }

        auto submitted = client.Submit(Move(request));
        if (!submitted || submitted.Value() != id) {
            return 5;
        }
    }

    // 서버가 첫 요청을 받은 뒤에만 barrier에 응답한다. 따라서 barrier 완료 시점에는
    // 첫 요청은 진행 중이고 나머지 세 요청은 대기 중이다.
    HttpClient barrier(allocator);
    if (!barrier.Initialize()) {
        return 6;
    }

    HttpRequest signal(allocator);
    if (!signal.TrySetUrl(argv[4]) || !barrier.Submit(Move(signal))) {
        return 7;
    }

    const uint64 deadline = platform::MonotonicNanoseconds() + 8'000'000'000ull;
    bool ready = false;
    while (platform::MonotonicNanoseconds() < deadline) {
        auto result = barrier.TryTakeCompletion();
        if (result) {
            ready = result.Value().outcome == HttpOutcome::Succeeded &&
                    result.Value().statusCode == 200;
            break;
        }

        if (result.Error() != ErrorCode::NotReady) {
            return 8;
        }

        platform::SleepFor(1);
    }

    if (!ready) {
        return 9;
    }

    platform::Thread threads[4];
    usize started = 0;
    for (auto& thread : threads) {
        if (thread.Start(&CancelAndShutdown, &client) != platform::ThreadStatus::Success) {
            break;
        }

        ++started;
    }

    bool joined = true;
    for (usize index = 0; index < started; ++index) {
        joined = threads[index].Join() == platform::ThreadStatus::Success && joined;
    }

    if (started != 4 || !joined) {
        return 10;
    }

    const uint64 shutdownReturnedNs = platform::MonotonicNanoseconds();
    bool seen[4]{};
    for (usize index = 0; index < 4; ++index) {
        auto result = client.TryTakeCompletion();
        if (!result || result.Value().id < 1 || result.Value().id > 4 ||
            result.Value().completedNs == 0 || result.Value().completedNs > shutdownReturnedNs ||
            result.Value().outcome != HttpOutcome::Cancelled || seen[result.Value().id - 1]) {
            return 11;
        }

        seen[result.Value().id - 1] = true;
    }

    return client.TryTakeCompletion() ? 12 : 0;
}

const bool ShutdownProbeRegistered =
    rocks::test::RegisterProcessProbe("http-shutdown", &HttpClientShutdownProbe);

TEST(HttpRequest_CurlProbeRegistered) {
#if ROCKS_MONOLITHIC
    CHECK(ProbeRegistered);
#endif
    CHECK(ClientProbeRegistered);
    CHECK(ShutdownProbeRegistered);
}

TEST(HttpRequest_ClientBoundsAndShutdownPreserveAcceptedCompletion) {
    SystemAllocator allocator;
    HttpClient client(allocator);
    HttpClientOptions options;
    options.maxRequests = 1;
    options.maxConcurrent = 1;
    REQUIRE(client.Initialize(options));

    HttpRequest first(allocator);
    REQUIRE(first.TrySetUrl("http://127.0.0.1:1/"));
    auto submitted = client.Submit(Move(first));
    REQUIRE(submitted);

    HttpRequest second(allocator);
    REQUIRE(second.TrySetUrl("http://127.0.0.1:2/"));
    auto rejected = client.Submit(Move(second));
    CHECK(!rejected);
    CHECK(rejected.Error() == ErrorCode::CapacityExceeded);
    CHECK(second.Url() == "http://127.0.0.1:2/");

    client.Shutdown();
    auto result = client.TryTakeCompletion();
    REQUIRE(result);
    CHECK(result.Value().id == submitted.Value());
    CHECK(result.Value().outcome == HttpOutcome::Cancelled ||
          result.Value().outcome == HttpOutcome::Failed);
    CHECK(!client.TryTakeCompletion());
    auto afterShutdown = client.Submit(Move(second));
    CHECK(!afterShutdown);
    CHECK(afterShutdown.Error() == ErrorCode::ShuttingDown);
    CHECK(second.Url() == "http://127.0.0.1:2/");
}

TEST(HttpRequest_ClientConcurrentShutdownKeepsEveryAcceptedCompletion) {
    SystemAllocator allocator;
    HttpClient client(allocator);
    HttpClientOptions options;
    options.maxRequests = 32;
    options.maxConcurrent = 4;
    REQUIRE(client.Initialize(options));

    for (uint64 id = 1; id <= 32; ++id) {
        HttpRequest request(allocator);
        REQUIRE(request.TrySetUrl("http://127.0.0.1:1/"));
        auto submitted = client.Submit(Move(request));
        REQUIRE(submitted);
        CHECK(submitted.Value() == id);
    }

    platform::Thread threads[4];
    usize started = 0;
    for (auto& thread : threads) {
        if (thread.Start(&CancelAndShutdown, &client) != platform::ThreadStatus::Success) {
            break;
        }

        ++started;
    }

    bool joined = true;
    for (usize index = 0; index < started; ++index) {
        joined = threads[index].Join() == platform::ThreadStatus::Success && joined;
    }

    REQUIRE(started == 4);
    REQUIRE(joined);

    bool seen[32]{};
    for (usize count = 0; count < 32; ++count) {
        auto result = client.TryTakeCompletion();
        REQUIRE(result);
        const uint64 id = result.Value().id;
        REQUIRE(id >= 1 && id <= 32);
        CHECK(!seen[id - 1]);
        seen[id - 1] = true;
        CHECK(result.Value().outcome == HttpOutcome::Cancelled ||
              result.Value().outcome == HttpOutcome::Failed);
    }

    CHECK(!client.TryTakeCompletion());
}

#if ROCKS_MONOLITHIC
TEST(HttpRequest_CurlRejectsInvalidAuthorityAndCredentials) {
    SystemAllocator allocator;
    CurlBackend backend;
    REQUIRE(backend.Initialize());
    constexpr const char* invalidUrls[] = {"http:///path", "http://user:password@localhost/"};
    for (const char* url : invalidUrls) {
        HttpRequest request(allocator);
        REQUIRE(request.TrySetUrl(url));
        CurlTransfer transfer(allocator, request, 64, 512);
        auto initialized = transfer.Initialize(backend, 1000, 2000);
        CHECK(!initialized);
        CHECK(initialized.Error() == ErrorCode::InvalidArgument);
        CHECK(!backend.Add(transfer));
    }
}

#endif

} // namespace http_curl_backend_tests_file

#endif
