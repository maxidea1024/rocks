#pragma once

#include "CurlTransfer.h"

namespace rocks::http::detail {

// libcurl multi handle 하나다(HttpClient 작업 스레드 소유). libcurl 전역 상태는 CurlGlobal 참조
// 수로 프로세스에 한 번만 초기화하므로 여러 backend가 동시에 있어도 된다. Wakeup을 제외한 모든
// 메서드는 같은 스레드에서 부르며, Wakeup과 Shutdown 사이의 수명 동기화는 소유자(HttpClient)가
// 보장한다.
//
// 사용 예(작업 스레드):
//   CurlBackend backend;
//   if (!backend.Initialize()) { return; }
//   for (;;) { (void)backend.Perform(); while (auto* done = backend.TakeCompleted()) { ... }
//              (void)backend.Wait(waitMs); }
class CurlBackend {
public:
    CurlBackend() noexcept = default;
    ~CurlBackend() noexcept;

    CurlBackend(const CurlBackend&) = delete;
    CurlBackend& operator=(const CurlBackend&) = delete;

    // 전역 상태를 얻고 multi handle을 만든다. 두 번째 호출이나 전역 초기화 실패는
    // DependencyFailed, multi handle 할당 실패는 OutOfMemory다.
    Result<void> Initialize() noexcept;
    // 초기화된 transfer를 붙인다/뗀다. 이 backend 것이 아니거나 상태가 맞지 않으면
    // InvalidArgument, libcurl 실패는 DependencyFailed다.
    Result<void> Add(CurlTransfer& transfer) noexcept;
    Result<void> Remove(CurlTransfer& transfer) noexcept;
    // 진행·대기다. libcurl 실패는 DependencyFailed다(소유자가 영구 실패로 다룬다).
    Result<void> Perform() noexcept;
    Result<void> Wait(uint32 timeoutMs) noexcept;
    // 다른 스레드에서 Wait를 깨운다.
    Result<void> Wakeup() noexcept;
    // 끝난 transfer 하나(없으면 nullptr)다. 결과(오류·상태 코드)를 채워 돌려준다.
    CurlTransfer* TakeCompleted() noexcept;
    // multi handle을 닫고 전역 상태를 반납한다. 살아 있는 transfer가 있으면 Fatal이다.
    void Shutdown() noexcept;

private:
    friend class CurlTransfer;

    void* multi_ = nullptr;
    usize liveTransfers_ = 0;
    bool globalAcquired_ = false;
};

} // namespace rocks::http::detail
