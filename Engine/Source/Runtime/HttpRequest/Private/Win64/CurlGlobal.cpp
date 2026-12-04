#include "CurlGlobal.h"

#include "../HttpRequestLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>
#include <Platform/Sync.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <curl/curl.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::http::detail {

namespace {

struct CurlGlobalState {
    platform::Mutex gate;
    usize references = 0;
};

// 함수 안 정적 객체다(첫 사용 때 스레드 안전하게 만든다 — 다른 정적 초기화 순서에 기대지 않는다).
CurlGlobalState& GlobalState() noexcept {
    static CurlGlobalState state;
    return state;
}

} // namespace

Result<void> AcquireCurlGlobal() noexcept {
    CurlGlobalState& state = GlobalState();
    platform::LockGuard lock(state.gate);
    if (state.references == NumericLimits<usize>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    if (state.references == 0) {
        if (const CURLcode code = curl_global_init(CURL_GLOBAL_DEFAULT); code != CURLE_OK) {
            Log::Error(LogHttpRequest, "libcurl global initialization failed ({Code})",
                       static_cast<int32>(code));
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    ++state.references;
    return Result<void>::Success();
}

void ReleaseCurlGlobal() noexcept {
    CurlGlobalState& state = GlobalState();
    platform::LockGuard lock(state.gate);
    if (state.references == 0) {
        platform::Fatal("libcurl global state was released without being acquired");
    }

    if (--state.references == 0) {
        curl_global_cleanup();
    }
}

} // namespace rocks::http::detail
