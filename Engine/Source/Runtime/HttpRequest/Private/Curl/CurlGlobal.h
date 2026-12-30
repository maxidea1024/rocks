#pragma once

#include <Core/Result.h>

namespace rocks::http::detail {

// libcurl 전역 상태(curl_global_init·cleanup)의 프로세스 참조 수다(UE
// FCurlHttpManager::InitCurl처럼 프로세스에 한 번 — 여러 HttpClient가 동시에 있어도 첫 획득이
// 초기화하고 마지막 반납이 정리한다). 어느 스레드에서 불러도 된다(내부 잠금). 획득에 성공한 만큼
// 반납해야 한다.
//
// 사용 예:
//   if (auto acquired = AcquireCurlGlobal(); !acquired) { return acquired; }
//   ...
//   ReleaseCurlGlobal();
// 실패: curl_global_init 실패는 DependencyFailed(Error 로그), 참조 수가 넘치면 Overflow다.
Result<void> AcquireCurlGlobal() noexcept;
// 반납한다. 획득 없이 부르면 Fatal이다.
void ReleaseCurlGlobal() noexcept;

} // namespace rocks::http::detail
