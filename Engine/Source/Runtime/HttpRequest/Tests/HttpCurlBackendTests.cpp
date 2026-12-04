#include <Base/Compiler.h>

// libcurl 전송 백엔드가 빌드되는 곳(HttpRequest.Build.cs — Windows x64)에서만 돈다.
#if ROCKS_PLATFORM_WINDOWS && ROCKS_ARCH_X64

#include <Core/Memory/SystemAllocator.h>
#include <HttpRequest/HttpClient.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

#if ROCKS_MONOLITHIC
#include <HttpRequest/Private/Win64/CurlBackend.h>
#endif

#include <string.h>

namespace rocks::test {

bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
}

namespace http_curl_backend_tests_file {

using namespace rocks;
using namespace rocks::http;

// 프로브는 시한을 두지 않는다 — 바깥 실행(Rocks.ToolTests HttpTransportTests)이 시한을 가진다.
// curl poll 한 번의 대기다(완료가 오면 그 전에 깬다).
constexpr uint32 ProbePollMs = 100;
// 응답 헤더 한도 시험의 한도다(시험 서버의 상태 줄보다 작다).
constexpr usize TinyHeaderBytes = 8;
// 시간 초과 시험의 전체 시한이다(서버는 이 요청에 답하지 않는다).
constexpr uint32 ProbeTimeoutMs = 300;
constexpr usize ShutdownProbeRequests = 4;

// 완료 알림을 기다리는 사건이다(HttpClient onCompletion — 폴링 대신 명시 gate).
struct CompletionGate {
    platform::ManualResetEvent signaled;

    Delegate<void()> Notifier() noexcept {
        return Delegate<void()>::CreateLambda([this]() noexcept { signaled.Signal(); });
    }

    // 완료 하나를 꺼낸다(없으면 알림을 기다린다). 대기 실패나 NotReady 외 오류는 그 오류다.
    Result<HttpCompletion> Take(HttpClient& client) noexcept {
        for (;;) {
            signaled.Reset();
            auto result = client.TryTakeCompletion();
            if (result || result.Error() != ErrorCode::NotReady) {
                return result;
            }

            if (signaled.Wait() != platform::WaitResult::Signaled) {
                return Result<HttpCompletion>::Failure(ErrorCode::DependencyFailed);
            }
        }
    }
};

#if ROCKS_MONOLITHIC
using namespace rocks::http::detail;

int HttpCurlProbe(int argc, const char* const* argv) noexcept {
    if (argc < 5) {
        return 2;
    }

    const bool post = strcmp(argv[3], "post") == 0;
    const bool limited = strcmp(argv[3], "limited") == 0;
    const bool headerLimited = strcmp(argv[3], "header-limited") == 0;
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

    CurlTransfer transfer(allocator, request, limited ? 2 : 1024,
                          headerLimited ? TinyHeaderBytes : 4096);
    if (!transfer.Initialize(backend, 3000, 5000) || !backend.Add(transfer)) {
        return 6;
    }

    CurlTransfer* completed = nullptr;
    while (completed == nullptr) {
        if (!backend.Perform()) {
            (void)backend.Remove(transfer);
            return 7;
        }

        completed = backend.TakeCompleted();
        if (completed == nullptr && !backend.Wait(ProbePollMs)) {
            (void)backend.Remove(transfer);
            return 8;
        }
    }

    if (!backend.Remove(transfer) || completed != &transfer) {
        return 9;
    }

    if (limited || headerLimited) {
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
    const bool headerLimited = strcmp(argv[3], "header-limited") == 0;
    SystemAllocator allocator;
    CompletionGate gate;
    HttpClient client(allocator);
    HttpClientOptions options;
    options.maxResponseBodyBytes = limited ? 2 : 1024;
    options.maxResponseHeaderBytes = headerLimited ? TinyHeaderBytes : 4096;
    if (!client.Initialize(options, gate.Notifier())) {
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

    auto result = gate.Take(client);
    if (!result) {
        return 7;
    }

    const HttpCompletion& response = result.Value();
    if (response.id != submitted.Value() || response.completedNs == 0 ||
        response.completedNs > platform::MonotonicNanoseconds()) {
        return 8;
    }

    if (limited || headerLimited) {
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

// argv: <hold URL> <barrier URL> <shutdown|cancel>. 서버는 첫 요청(/hold)을 받은 뒤에만
// barrier에 답한다. 따라서 barrier가 끝나면 첫 요청은 진행 중이고 나머지 셋은 대기 중이다.
// shutdown: 네 스레드가 동시에 Cancel·Shutdown — 모든 완료가 Cancelled.
// cancel: 진행 중인 첫 요청만 Cancel — 그 완료가 Shutdown 전에 Cancelled로 온다.
int HttpClientShutdownProbe(int argc, const char* const* argv) noexcept {
    if (argc < 6) {
        return 2;
    }

    const bool cancelOnly = strcmp(argv[5], "cancel") == 0;
    SystemAllocator allocator;
    CompletionGate gate;
    HttpClient client(allocator);
    HttpClientOptions options;
    options.maxRequests = ShutdownProbeRequests;
    options.maxConcurrent = 1;
    options.timeoutMs = 10'000;
    if (!client.Initialize(options, gate.Notifier())) {
        return 3;
    }

    for (uint64 id = 1; id <= ShutdownProbeRequests; ++id) {
        HttpRequest request(allocator);
        if (!request.TrySetUrl(argv[3])) {
            return 4;
        }

        auto submitted = client.Submit(Move(request));
        if (!submitted || submitted.Value() != id) {
            return 5;
        }
    }

    CompletionGate barrierGate;
    HttpClient barrier(allocator);
    if (!barrier.Initialize({}, barrierGate.Notifier())) {
        return 6;
    }

    HttpRequest signal(allocator);
    if (!signal.TrySetUrl(argv[4]) || !barrier.Submit(Move(signal))) {
        return 7;
    }

    auto barrierResult = barrierGate.Take(barrier);
    if (!barrierResult || barrierResult.Value().outcome != HttpOutcome::Succeeded ||
        barrierResult.Value().statusCode != 200) {
        return 8;
    }

    if (cancelOnly) {
        if (!client.Cancel(1)) {
            return 9;
        }

        auto cancelled = gate.Take(client);
        if (!cancelled || cancelled.Value().id != 1 ||
            cancelled.Value().outcome != HttpOutcome::Cancelled ||
            cancelled.Value().error != ErrorCode::Cancelled) {
            return 10;
        }

        client.Shutdown();
        for (uint64 id = 2; id <= ShutdownProbeRequests; ++id) {
            auto result = client.TryTakeCompletion();
            if (!result || result.Value().outcome != HttpOutcome::Cancelled) {
                return 11;
            }
        }

        return client.TryTakeCompletion() ? 12 : 0;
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
        return 13;
    }

    const uint64 shutdownReturnedNs = platform::MonotonicNanoseconds();
    bool seen[ShutdownProbeRequests]{};
    for (usize index = 0; index < ShutdownProbeRequests; ++index) {
        auto result = client.TryTakeCompletion();
        if (!result || result.Value().id < 1 || result.Value().id > ShutdownProbeRequests ||
            result.Value().completedNs == 0 || result.Value().completedNs > shutdownReturnedNs ||
            result.Value().outcome != HttpOutcome::Cancelled || seen[result.Value().id - 1]) {
            return 14;
        }

        seen[result.Value().id - 1] = true;
    }

    return client.TryTakeCompletion() ? 15 : 0;
}

const bool ShutdownProbeRegistered =
    rocks::test::RegisterProcessProbe("http-shutdown", &HttpClientShutdownProbe);

// argv: <hold URL>. 서버는 이 요청에 답하지 않는다 — 전체 시한이 지나면 TimedOut으로 끝나야 한다.
int HttpClientTimeoutProbe(int argc, const char* const* argv) noexcept {
    if (argc < 4) {
        return 2;
    }

    SystemAllocator allocator;
    CompletionGate gate;
    HttpClient client(allocator);
    HttpClientOptions options;
    options.connectTimeoutMs = ProbeTimeoutMs;
    options.timeoutMs = ProbeTimeoutMs;
    if (!client.Initialize(options, gate.Notifier())) {
        return 3;
    }

    HttpRequest request(allocator);
    if (!request.TrySetUrl(argv[3]) || !client.Submit(Move(request))) {
        return 4;
    }

    auto result = gate.Take(client);
    if (!result) {
        return 5;
    }

    return result.Value().outcome == HttpOutcome::TimedOut ? 0 : 6;
}

const bool TimeoutProbeRegistered =
    rocks::test::RegisterProcessProbe("http-timeout", &HttpClientTimeoutProbe);

TEST(HttpRequest_CurlProbeRegistered) {
#if ROCKS_MONOLITHIC
    CHECK(ProbeRegistered);
#endif
    CHECK(ClientProbeRegistered);
    CHECK(ShutdownProbeRegistered);
    CHECK(TimeoutProbeRegistered);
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

// 보관 중인 요청의 바이트 합(URL·method·헤더·본문)이 maxRequestBytes를 넘으면 받지 않는다.
TEST(HttpRequest_ClientRejectsRequestBytesOverLimit) {
    SystemAllocator allocator;
    HttpClient client(allocator);
    HttpClientOptions options;
    options.maxRequestBytes = 32;
    REQUIRE(client.Initialize(options));

    HttpRequest request(allocator);
    REQUIRE(request.TrySetUrl("http://127.0.0.1:1/a-path-that-is-longer-than-the-limit"));
    auto rejected = client.Submit(Move(request));
    CHECK(!rejected);
    CHECK(rejected.Error() == ErrorCode::CapacityExceeded);
    CHECK(!request.Url().IsEmpty());
}

// HEAD에 본문을 실을 수 없다 — 연결 전에 Failed · Unsupported로 끝난다.
TEST(HttpRequest_ClientRejectsHeadWithBody) {
    SystemAllocator allocator;
    CompletionGate gate;
    HttpClient client(allocator);
    REQUIRE(client.Initialize({}, gate.Notifier()));

    HttpRequest request(allocator);
    constexpr uint8 body[] = {'x'};
    REQUIRE(request.TrySetUrl("http://127.0.0.1:1/"));
    REQUIRE(request.TrySetMethod("HEAD"));
    REQUIRE(request.TrySetBody(body));
    REQUIRE(client.Submit(Move(request)));
    auto result = gate.Take(client);
    REQUIRE(result);
    CHECK(result.Value().outcome == HttpOutcome::Failed);
    CHECK(result.Value().error == ErrorCode::Unsupported);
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

// libcurl 전역 상태는 backend마다가 아니라 프로세스에 한 번이다 — 둘이 함께 살아도 되고 먼저
// 사라진 쪽이 다른 쪽의 전역 상태를 정리하지 않는다.
TEST(HttpRequest_CurlBackendsShareGlobalState) {
    CurlBackend first;
    REQUIRE(first.Initialize());
    {
        CurlBackend second;
        REQUIRE(second.Initialize());
        CHECK(second.Perform());
    }

    CHECK(first.Perform());
    CHECK(first.Wakeup());
}

#endif

} // namespace http_curl_backend_tests_file

#endif
