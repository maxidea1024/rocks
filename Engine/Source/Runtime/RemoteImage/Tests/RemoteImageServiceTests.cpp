#include <Core/Memory/SystemAllocator.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <RemoteImage/RemoteImageService.h>
#include <TestSupport/Test.h>

namespace rocks::test {

bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
}

namespace remote_image_service_tests_file {

using namespace rocks;
using namespace rocks::image;

// 서비스가 Pump할 일을 알리는 사건이다(onProgress — 폴링 대신 명시 gate). 프로브 프로세스 하나에
// 서비스 하나라 파일 범위에 둔다. 시한은 바깥 실행(Rocks.ToolTests)이 가진다.
platform::ManualResetEvent ServiceProgress;

Delegate<void()> ProgressNotifier() noexcept {
    return Delegate<void()>::CreateLambda([]() noexcept { ServiceProgress.Signal(); });
}

// 한 번 Pump하고, 아직 할 일이 남았으면 알림을 기다린다(Reset 뒤 Pump라 그 사이 알림을 놓치지
// 않는다). 대기 실패는 거짓이다.
bool PumpOnce(RemoteImageService& service, bool& pending) noexcept {
    ServiceProgress.Reset();
    pending = service.Pump();
    return !pending || ServiceProgress.Wait() == platform::WaitResult::Signaled;
}

bool WaitForResult(RemoteImageService& service, const RemoteImageHandle& handle) noexcept {
    for (;;) {
        ServiceProgress.Reset();
        service.Pump();
        if (handle.State() != RemoteImageState::Loading) {
            return true;
        }

        if (ServiceProgress.Wait() != platform::WaitResult::Signaled) {
            return false;
        }
    }
}

struct Pixel {
    uint8 red;
    uint8 green;
    uint8 blue;
    uint8 alpha;
};

constexpr Pixel RgbaPng{200, 101, 33, 129};
constexpr Pixel GrayAlphaPng{68, 68, 68, 136};
constexpr Pixel GrayJpeg{128, 128, 128, 255};

bool Shows(const RemoteImageHandle& handle, Pixel expected) noexcept {
    const auto pixels = handle.Pixels();
    return handle.State() == RemoteImageState::Ready && handle.Error() == ErrorCode::None &&
           handle.Width() == 1 && handle.Height() == 1 && pixels.Size() == 4 &&
           pixels[0] == expected.red && pixels[1] == expected.green && pixels[2] == expected.blue &&
           pixels[3] == expected.alpha;
}

bool Failed(const RemoteImageHandle& handle) noexcept {
    return handle.State() == RemoteImageState::Failed && handle.Error() != ErrorCode::None &&
           handle.Pixels().IsEmpty() && handle.Width() == 0 && handle.Height() == 0;
}

int SharedAndCached(RemoteImageService& service, StringView raw, StringView wire) noexcept {
    auto first = service.Request(raw);
    auto second = service.Request(wire);
    if (!first || !second || first.Value().State() != RemoteImageState::Loading ||
        first.Value() != second.Value() || first.Value().Url() != wire) {
        return 10;
    }

    first.Value() = {};
    if (!WaitForResult(service, second.Value()) || !Shows(second.Value(), RgbaPng)) {
        return 11;
    }

    second.Value() = {};
    auto warm = service.Request(raw);
    return warm && Shows(warm.Value(), RgbaPng) ? 0 : 12;
}

int NoStore(RemoteImageService& service, StringView url) noexcept {
    auto first = service.Request(url);
    if (!first || !WaitForResult(service, first.Value()) || !Shows(first.Value(), RgbaPng)) {
        return 20;
    }

    // 첫 관찰자가 계속 표시하는 동안에도 새 요청은 서버에서 두 번째 이미지를 받아야 한다.
    auto second = service.Request(url);
    if (!second || second.Value().State() != RemoteImageState::Loading ||
        !WaitForResult(service, second.Value()) || !Shows(second.Value(), GrayAlphaPng)) {
        return 21;
    }

    return Shows(first.Value(), RgbaPng) ? 0 : 22;
}

int OutOfOrder(RemoteImageService& service, const char* const* urls) noexcept {
    auto previous = service.Request(urls[0]);
    if (!previous) {
        return 30;
    }

    RemoteImageHandle current = previous.Value();
    auto next = service.Request(urls[1]);
    if (!next) {
        return 31;
    }

    current = next.Value();
    if (!WaitForResult(service, current) || !Shows(current, GrayJpeg) ||
        previous.Value().State() != RemoteImageState::Loading) {
        return 32;
    }

    // 현재 구독의 결과를 검사한 뒤에만 서버가 이전 요청의 응답을 보낼 수 있다.
    auto release = service.Request(urls[2]);
    if (!release || !WaitForResult(service, previous.Value()) ||
        !Shows(previous.Value(), RgbaPng) || !WaitForResult(service, release.Value()) ||
        !Shows(release.Value(), GrayAlphaPng)) {
        return 33;
    }

    return Shows(current, GrayJpeg) ? 0 : 34;
}

int FailedThenRetry(RemoteImageService& service, StringView url) noexcept {
    auto failed = service.Request(url);
    if (!failed || !WaitForResult(service, failed.Value()) || !Failed(failed.Value())) {
        return 40;
    }

    auto retried = service.Request(url);
    if (!retried || !WaitForResult(service, retried.Value()) || !Shows(retried.Value(), GrayJpeg)) {
        return 41;
    }

    return Failed(failed.Value()) ? 0 : 42;
}

int ShutdownWhileLoading(RemoteImageService& service, const char* const* urls) noexcept {
    auto pending = service.Request(urls[0]);
    auto barrier = service.Request(urls[1]);
    if (!pending || !barrier || !WaitForResult(service, barrier.Value()) ||
        !Shows(barrier.Value(), GrayJpeg) || pending.Value().State() != RemoteImageState::Loading) {
        return 50;
    }

    service.Shutdown();
    if (!Failed(pending.Value()) || !Shows(barrier.Value(), GrayJpeg)) {
        return 51;
    }

    return service.Request(urls[0]) ? 52 : 0;
}

int BoundedEntries(RemoteImageService& service, const char* const* urls) noexcept {
    auto first = service.Request(urls[0]);
    auto duplicate = service.Request(urls[0]);
    auto rejected = service.Request(urls[1]);
    if (!first || !duplicate || rejected || rejected.Error() != ErrorCode::CapacityExceeded) {
        return 60;
    }

    if (!WaitForResult(service, first.Value()) || !Shows(duplicate.Value(), RgbaPng)) {
        return 61;
    }

    duplicate.Value() = {};
    auto second = service.Request(urls[1]);
    if (!second || !WaitForResult(service, second.Value()) || !Shows(second.Value(), GrayJpeg) ||
        !Shows(first.Value(), RgbaPng)) {
        return 62;
    }

    second.Value() = {};
    auto evicted = service.Request(urls[0]);
    if (!evicted || evicted.Value().State() != RemoteImageState::Loading ||
        !WaitForResult(service, evicted.Value()) || !Shows(evicted.Value(), RgbaPng)) {
        return 63;
    }

    return 0;
}

int DecodeBudget(RemoteImageService& service, const char* const* urls) noexcept {
    constexpr usize dimension = 256;
    const auto decoded = [](const RemoteImageHandle& image) noexcept {
        return image.State() == RemoteImageState::Ready && image.Width() == dimension &&
               image.Height() == dimension && image.Pixels().Size() == dimension * dimension * 4 &&
               image.Pixels()[0] == 0 && image.Pixels()[3] == 0;
    };
    {
        auto first = service.Request(urls[0]);
        if (!first || !WaitForResult(service, first.Value()) || !decoded(first.Value())) {
            return 90;
        }

        auto cached = service.Request(urls[0]);
        if (!cached || !decoded(cached.Value())) {
            return 91;
        }
    }

    {
        // 이전 픽셀은 이제 캐시만 보유한다. 새 이미지의 디코딩 최고 사용량을 충족하려면
        // 이전 픽셀을 내보내야 하며, 같은 HTTP 본문을 다시 요청할 필요는 없다.
        auto second = service.Request(urls[1]);
        if (!second || !WaitForResult(service, second.Value()) || !decoded(second.Value())) {
            return 92;
        }
    }

    auto evicted = service.Request(urls[0]);
    if (!evicted || evicted.Value().State() != RemoteImageState::Loading ||
        !WaitForResult(service, evicted.Value()) || !decoded(evicted.Value())) {
        return 93;
    }

    return 0;
}

int DiskLoad(RemoteImageService& service, StringView url, StringView expected) noexcept {
    auto image = service.Request(url);
    if (!image || !WaitForResult(service, image.Value())) {
        return 80;
    }

    const bool clear = expected == "clear";
    const bool correct =
        expected == "failed"
            ? Failed(image.Value())
            : Shows(image.Value(), expected == "rgba" || clear ? RgbaPng : GrayAlphaPng);
    if (!correct) {
        return 81;
    }

    if (clear) {
        if (service.PollClearCache().Error() != ErrorCode::NotReady || !service.BeginClearCache() ||
            service.Request(url).Error() != ErrorCode::Busy ||
            service.BeginClearCache().Error() != ErrorCode::Busy) {
            return 83;
        }
    }

    // 비동기 쓰기까지 완료한 뒤 프로세스를 끝낸다. 다음 프로세스는 같은 디렉터리만 받는다.
    for (bool pending = true; pending;) {
        if (!PumpOnce(service, pending)) {
            return 82;
        }
    }

    if (clear) {
        const auto cleared = service.PollClearCache();
        if (!cleared || !cleared.Value() || !Shows(image.Value(), RgbaPng)) {
            return 84;
        }
    }

    return 0;
}

int RemoteImageProbe(int argc, const char* const* argv) noexcept {
    if (argc != 7) {
        return 2;
    }

    SystemAllocator allocator;
    RemoteImageService service(allocator);
    const StringView scenario(argv[3]);
    RemoteImageOptions options;
    if (scenario == "disk") {
        options.cacheDirectory = argv[5];
        options.maxDiskBytes = 1024 * 1024;
    } else if (scenario == "thumbnail") {
        options.maxOutputDimension = 2;
    } else if (scenario == "decode-budget") {
        options.decodeBudgetBytes = 640 * 1024;
    } else if (scenario == "bounded-entries") {
        options.maxEntries = 1;
        options.maxTransfers = 1;
        options.decodeWorkers = 1;
    } else if (scenario == "encoded-limit") {
        options.maxEncodedBytes = 32;
    } else if (scenario == "pixel-limit") {
        options.maxPixelBytes = 3;
    }

    if (!service.Initialize(options, ProgressNotifier())) {
        return 3;
    }

    if (scenario == "disk") {
        return DiskLoad(service, argv[4], argv[6]);
    }

    if (scenario == "thumbnail") {
        auto image = service.Request(argv[4]);
        if (!image || !WaitForResult(service, image.Value()) ||
            image.Value().State() != RemoteImageState::Ready || image.Value().Width() != 2 ||
            image.Value().Height() != 1 || image.Value().Pixels().Size() != 8) {
            return 100;
        }

        const uint8 expected[] = {255, 0, 0, 128, 0, 255, 0, 255};
        for (usize channel = 0; channel < sizeof(expected); ++channel) {
            if (image.Value().Pixels()[channel] != expected[channel]) {
                return 101;
            }
        }

        return 0;
    }

    if (scenario == "decode-budget") {
        return DecodeBudget(service, argv + 4);
    }

    if (scenario == "shared-cache") {
        return SharedAndCached(service, argv[4], argv[5]);
    }

    if (scenario == "no-store") {
        return NoStore(service, argv[4]);
    }

    if (scenario == "out-of-order") {
        return OutOfOrder(service, argv + 4);
    }

    if (scenario == "http-error" || scenario == "corrupt") {
        return FailedThenRetry(service, argv[4]);
    }

    if (scenario == "shutdown") {
        return ShutdownWhileLoading(service, argv + 4);
    }

    if (scenario == "bounded-entries") {
        return BoundedEntries(service, argv + 4);
    }

    if (scenario == "encoded-limit" || scenario == "pixel-limit") {
        auto limited = service.Request(argv[4]);
        return limited && WaitForResult(service, limited.Value()) && Failed(limited.Value()) &&
                       limited.Value().Error() == ErrorCode::CapacityExceeded
                   ? 0
                   : 70;
    }

    return 4;
}

const bool ProbeRegistered = rocks::test::RegisterProcessProbe("remote-image", &RemoteImageProbe);

TEST(RemoteImage_EmptyHandleAndProcessProbeRegistration) {
    RemoteImageHandle empty;
    CHECK(empty.State() == RemoteImageState::Empty);
    CHECK(empty.Pixels().IsEmpty());
    CHECK(empty.Width() == 0);
    CHECK(empty.Height() == 0);
    CHECK(ProbeRegistered);
}

} // namespace remote_image_service_tests_file
