#include <Core/Memory/SystemAllocator.h>
#include <HttpCache/CachedHttpClient.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

namespace rocks::test {

bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
}

namespace cached_http_client_tests_file {

using namespace rocks;
using namespace rocks::http;

// 시험은 시한을 두지 않는다 — 바깥 실행(Rocks.ToolTests)이 시한을 가진다. 굶긴 스케줄러 시험은
// 후처리 대기 시간 제한(Busy 대체)을 보려고 이 간격으로도 Pump한다.
constexpr uint32 StarvedPumpCadenceMs = 20;

Span<const uint8> Bytes(StringView value) noexcept {
    return {reinterpret_cast<const uint8*>(value.Data()), value.ByteCount()};
}

// Pump할 일이 생기면 깨우는 사건이다(CachedHttpClient onProgress — 폴링 대신 명시 gate). Reset 뒤
// Pump하므로 그 사이 알림을 놓치지 않는다.
struct ProgressGate {
    platform::ManualResetEvent signaled;

    Delegate<void()> Notifier() noexcept {
        return Delegate<void()>::CreateLambda([this]() noexcept { signaled.Signal(); });
    }

    // 알림을 기다린다(cadenceMs가 무한이 아니면 그 간격으로도 깨어난다 — 시각으로 판정하는 시간
    // 제한 경로를 Pump하는 프레임 간격이다).
    bool Wait(uint32 cadenceMs = platform::InfiniteTimeout) noexcept {
        const auto waited = signaled.Wait(cadenceMs);
        return waited == platform::WaitResult::Signaled || waited == platform::WaitResult::TimedOut;
    }
};

struct Representation {
    StringView mediaType;
    StringView language;
    Span<const uint8> body;
};

bool Fetch(CachedHttpClient& client, ProgressGate& gate, Allocator& allocator, StringView url,
           const Representation& variant, HttpCacheSource expectedSource,
           StringView extraHeader = {}, StringView extraValue = {}) noexcept {
    HttpRequest request(allocator);
    if (!request.TrySetUrl(url) || !request.Headers().TryAdd("Accept", Bytes(variant.mediaType)) ||
        !request.Headers().TryAdd("Accept-Language", Bytes(variant.language)) ||
        (!extraHeader.IsEmpty() && !request.Headers().TryAdd(extraHeader, Bytes(extraValue)))) {
        return false;
    }

    auto submitted = client.Submit(Move(request));
    if (!submitted) {
        return false;
    }

    for (;;) {
        gate.signaled.Reset();
        (void)client.Pump();
        auto completed = client.TryTakeCompletion();
        if (!completed) {
            if (completed.Error() != ErrorCode::NotReady || !gate.Wait()) {
                return false;
            }

            continue;
        }

        const auto& result = completed.Value();
        const auto& response = result.response;
        if (result.source != expectedSource || response.id != submitted.Value() ||
            response.outcome != HttpOutcome::Succeeded || response.error != ErrorCode::None ||
            response.statusCode != 200 || response.body.Size() != variant.body.Size()) {
            return false;
        }

        for (usize i = 0; i < variant.body.Size(); ++i) {
            if (response.body[i] != variant.body[i]) {
                return false;
            }
        }

        const StringView headers(reinterpret_cast<const char*>(response.rawHeaders.Data()),
                                 response.rawHeaders.Size());
        return headers.Contains(variant.mediaType, StringComparison::IgnoreAsciiCase);
    }
}

int CacheClientProbe(int argc, const char* const* argv) noexcept {
    if (argc != 5) {
        return 2;
    }

    SystemAllocator allocator;
    WorkerScheduler io(allocator);
    if (!io.Start()) {
        return 3;
    }

    ProgressGate gate;
    CachedHttpClient client(allocator);
    if (!client.Initialize({}, io, argv[4], 1024 * 1024, gate.Notifier())) {
        return 4;
    }

    HttpRequest post(allocator);
    const auto payload = Bytes("save");
    if (!post.TrySetUrl(argv[3]) || !post.TrySetMethod("POST") || !post.TrySetBody(payload)) {
        return 5;
    }

    auto rejected = client.Submit(Move(post));
    if (rejected || rejected.Error() != ErrorCode::Unsupported || post.Method() != "POST" ||
        post.Url() != StringView(argv[3]) || post.Body().Size() != payload.Size() ||
        StringView(reinterpret_cast<const char*>(post.Body().Data()), post.Body().Size()) !=
            "save" ||
        client.Pump() || client.TryTakeCompletion()) {
        return 6;
    }

    constexpr uint8 binary[] = {0x00, 0xff, 0x13, 0x37};
    const Representation variants[] = {
        {"application/json", "ko", Bytes("{\"lang\":\"ko\"}")},
        {"application/json", "en", Bytes("{\"lang\":\"en\"}")},
        {"application/octet-stream", "ko", binary},
    };

    // 같은 URL에 변형을 모두 저장한 뒤 다시 조회한다. 키가 Accept나 Accept-Language 중
    // 하나라도 놓치면 다른 변형의 검증자가 서버에 가거나 바이트 비교가 실패한다.
    const HttpCacheSource sequence[] = {HttpCacheSource::Network, HttpCacheSource::Revalidated,
                                        HttpCacheSource::DiskCache};
    int phase = 0;
    for (HttpCacheSource expected : sequence) {
        for (const auto& variant : variants) {
            if (!Fetch(client, gate, allocator, argv[3], variant, expected)) {
                return 10 + phase;
            }
        }

        ++phase;
    }

    const Representation secret{"application/json", "ko", Bytes("{\"private\":true}")};
    for (int i = 0; i < 2; ++i) {
        if (!Fetch(client, gate, allocator, argv[3], secret, HttpCacheSource::Network,
                   "Authorization", "Bearer fixture-private") ||
            !Fetch(client, gate, allocator, argv[3], secret, HttpCacheSource::Network, "Cookie",
                   "fixture=private") ||
            !Fetch(client, gate, allocator, argv[3], secret, HttpCacheSource::Network, "X-Profile",
                   "fixture-private")) {
            return 20;
        }
    }

    // 우회한 응답이 익명 표현을 교체하지 않았는지 캐시를 다시 읽어 확인한다.
    return Fetch(client, gate, allocator, argv[3], variants[0], HttpCacheSource::DiskCache) ? 0
                                                                                            : 21;
}

const bool ProbeRegistered = rocks::test::RegisterProcessProbe("http-cache", &CacheClientProbe);

bool StarvedResponse(CachedHttpClient& client, ProgressGate& gate, Allocator& allocator,
                     StringView url, bool cancel) noexcept {
    HttpRequest primary(allocator);
    HttpRequest barrier(allocator);
    if (!primary.TrySetUrl(url) || !barrier.TrySetUrl(url) ||
        !barrier.Headers().TryAdd("X-Barrier", Bytes("yes"))) {
        return false;
    }

    auto first = client.Submit(Move(primary));
    auto second = client.Submit(Move(barrier));
    if (!first || !second) {
        return false;
    }

    // 동시 전송이 1개여서 두 번째 응답이 도착하려면 첫 전송부터 끝나야 한다. 두 번째는
    // 추가 헤더를 가진 직접 GET이므로 첫 번째만 캐시 정책 작업을 게시할 자리를 기다린다.
    bool sawBarrier = false;
    for (;;) {
        gate.signaled.Reset();
        (void)client.Pump();
        auto done = client.TryTakeCompletion();
        if (!done) {
            if (done.Error() != ErrorCode::NotReady || !gate.Wait(StarvedPumpCadenceMs)) {
                return false;
            }

            continue;
        }

        if (done.Value().response.id == second.Value()) {
            if (sawBarrier || done.Value().response.statusCode != 200 ||
                done.Value().response.outcome != HttpOutcome::Succeeded) {
                return false;
            }

            sawBarrier = true;
            if (cancel) {
                if (!client.Cancel(first.Value())) {
                    return false;
                }

                // 스케줄러를 비우거나 다음 프레임까지 기다릴 필요 없이 완료를 소비한다.
                auto cancelled = client.TryTakeCompletion();
                return cancelled && cancelled.Value().response.id == first.Value() &&
                       cancelled.Value().response.outcome == HttpOutcome::Cancelled &&
                       !client.Pump() && !client.TryTakeCompletion();
            }

            continue;
        }

        const auto& response = done.Value().response;
        return sawBarrier && response.id == first.Value() &&
               done.Value().source == HttpCacheSource::Network &&
               done.Value().cacheError == ErrorCode::Busy && done.Value().freshMs == 0 &&
               response.statusCode == 200 && response.outcome == HttpOutcome::Succeeded &&
               StringView(reinterpret_cast<const char*>(response.body.Data()),
                          response.body.Size()) == "ready" &&
               !client.Pump() && !client.TryTakeCompletion();
    }
}

int StarvedCacheProbe(int argc, const char* const* argv) noexcept {
    if (argc != 4) {
        return 2;
    }

    SystemAllocator allocator;
    WorkerScheduler io(allocator);
    if (!io.Start({.workerCount = 1, .maxInFlight = 1})) {
        return 3;
    }

    auto blocked = io.TryCreateEvent();
    ProgressGate gate;
    CachedHttpClient client(allocator);
    HttpClientOptions options;
    options.maxConcurrent = 1;
    options.timeoutMs = 1500;
    if (!blocked ||
        !client.Initialize(options, io, {}, CachedHttpDefaultMaxDiskBytes, gate.Notifier())) {
        return 4;
    }

    if (!StarvedResponse(client, gate, allocator, argv[3], true) ||
        !StarvedResponse(client, gate, allocator, argv[3], false)) {
        return 5;
    }

    return io.Stats().inFlight == 1 ? 0 : 6;
}

const bool StarvedProbeRegistered =
    rocks::test::RegisterProcessProbe("http-cache-starved", &StarvedCacheProbe);

TEST(HttpCache_ClientProcessProbeRegistration) {
    CHECK(ProbeRegistered);
    CHECK(StarvedProbeRegistered);
}

} // namespace cached_http_client_tests_file
