#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <HttpRequest/HttpClient.h>

namespace rocks {

class WorkerScheduler;
}

namespace rocks::http {

namespace detail {

struct CachedHttpState;
}

// 디스크 캐시 크기의 기본 상한이다(게시된 레코드 파일 합계).
inline constexpr uint64 CachedHttpDefaultMaxDiskBytes = 64 * 1024 * 1024;

enum class HttpCacheSource : uint8 {
    Network,
    DiskCache,
    Revalidated
};

// freshMs는 receivedMs(단조 시계 밀리초) 시점에서 이미 Age와 디스크 보관 시간을 뺀 값이다.
// 일반 호출자는 response의 HTTP 상태와 헤더, 본문을 읽는다. 검증한 304는 보관본의 200으로 전달한다.
struct CachedHttpCompletion {
    explicit CachedHttpCompletion(Allocator& allocator) noexcept : response(allocator) {
    }

    HttpCompletion response;
    HttpCacheSource source = HttpCacheSource::Network;
    // 선택적 저장소/스케줄러의 오류다. 유효한 네트워크 응답은 response에 그대로 전달한다.
    ErrorCode cacheError = ErrorCode::None;
    uint64 receivedMs = 0;
    uint64 freshMs = 0;
};

// 게임/에디터의 한 소유 스레드에서 사용하는 선택적 HTTP 응답 캐시다. 파일 처리와 응답 헤더
// 분석은 ioWorkers에 게시한다. allocator는 결과보다 오래 살아야 하고 여러 스레드에서 사용할 수
// 있어야 한다. ioWorkers는 Shutdown이 끝날 때까지 동작해야 한다. 빈 경로는 영속 캐시를 끈다. 같은
// 키로 진행 중인 각 호출도 자신의 ID, 결과, 취소를 가진다.
//
// 사용 예(소유 스레드):
//   CachedHttpClient cache(allocator);
//   platform::ManualResetEvent progress;
//   (void)cache.Initialize({}, workers, "Saved/HttpCache", CachedHttpDefaultMaxDiskBytes,
//                          Delegate<void()>::CreateLambda([&]() noexcept { progress.Signal(); }));
//   auto id = cache.Submit(Move(request));
//   while (cache.Pump()) { (void)progress.Wait(); progress.Reset(); }
//   auto done = cache.TryTakeCompletion(); // done.Value().source·response
class ROCKS_HTTPCACHE_API CachedHttpClient {
public:
    explicit CachedHttpClient(Allocator& allocator) noexcept;
    ~CachedHttpClient() noexcept;

    CachedHttpClient(const CachedHttpClient&) = delete;
    CachedHttpClient& operator=(const CachedHttpClient&) = delete;

    // Initialize부터 소멸까지 ioWorkers 외부의 동일한 소유 스레드에서 호출한다. 해당
    // 스케줄러 작업 안에서 초기화를 시도하면 자기 작업 회수를 방지하기 위해 WrongThread다.
    // onProgress는 Pump할 일이 생기면(전송 완료·파일 작업 끝) 작업 스레드에서 부른다 — 소유
    // 스레드를 깨우는 데만 쓰고(이벤트·창 깨우기) 이 객체를 부르지 않는다. 시간 제한은 Pump가
    // 시각으로 판정하므로 알림 없이도 주기적으로 Pump해야 한다. 오류: 두 번째 호출은 AlreadyExists,
    // 디스크·전송 초기화 실패는 그 오류다.
    Result<void> Initialize(HttpClientOptions options, WorkerScheduler& ioWorkers,
                            StringView cacheDirectory = {},
                            uint64 maxDiskBytes = CachedHttpDefaultMaxDiskBytes,
                            Delegate<void()> onProgress = {}) noexcept;
    // GET 전용이다. 다른 메서드는 Unsupported로 거절하며 입력은 호출자에게 남는다.
    // 호출자가 직접 보낸 조건부 GET·Range·인증·쿠키·Cache-Control 요청은 캐시를 거치지 않고 일반
    // HTTP 결과(304·206 포함)를 그대로 받는다. 오류: Initialize 전 NotReady, Shutdown 뒤
    // ShuttingDown, 캐시 삭제 중 Busy, 요청 수·바이트 한도 초과 CapacityExceeded, id 고갈 Overflow,
    // 전송 거절은 그 오류, 할당 실패는 OutOfMemory다.
    Result<uint64> Submit(HttpRequest&& request) noexcept;
    // 요청을 취소한다(완료는 Cancelled로 온다). 그 id가 없거나 이미 끝났으면 NotFound다.
    Result<void> Cancel(uint64 id) noexcept;

    // 파일 작업, 전송, 검증 및 후속 저장을 수거한다. 미완료 요청이 있으면 true다. 수신 뒤
    // timeoutMs 동안 정책 작업을 시작할 수 없으면 cacheError=Busy로 네트워크 결과를
    // 반환하고 해당 세션의 디스크 재사용을 중지한다. 실행 중인 파일 작업은 종료까지 수거한다.
    bool Pump() noexcept;

    // 수락 전에 시작된 미완료 요청을 취소하고 파일 작업을 모두 회수한 뒤 워커에서 전용
    // 캐시를 비운다. 삭제 중 Submit 및 중복 Begin은 Busy다. Pump가 진행하며 이미 반환한
    // 본문과 수거 대기 중인 완료는 계속 유효하다. 오류가 발생하면 다음 Begin에서 재시도한다.
    Result<void> BeginClearCache() noexcept;
    // 시작 전 NotReady, 진행 중 false, 완료 시 true 또는 파일·스케줄러 오류다.
    // 최종 결과는 다음 삭제 요청이 수락될 때까지 유지한다.
    Result<bool> PollClearCache() const noexcept;
    // 끝난 요청 하나를 꺼낸다(Pump가 확정한 것). 없으면 NotReady다.
    Result<CachedHttpCompletion> TryTakeCompletion() noexcept;

    // 처리 중인 파일 작업이 끝나야 반환한다. 이미 확정된 결과 및 취소 완료는 이후에도 소비할 수
    // 있다. ioWorkers의 작업 안에서 부르면 Fatal이다(자기 작업을 기다리는 교착·해제 후 사용).
    void Shutdown() noexcept;

private:
    Allocator& allocator_;
    SharedPtr<detail::CachedHttpState> state_;
};

} // namespace rocks::http
