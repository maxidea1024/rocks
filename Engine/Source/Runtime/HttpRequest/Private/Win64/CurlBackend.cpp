#include "CurlBackend.h"

#include "CurlGlobal.h"

#include <Base/NumericLimits.h>
#include <Platform/Fatal.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <curl/curl.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::http::detail {

CurlBackend::~CurlBackend() noexcept {
    Shutdown();
}

Result<void> CurlBackend::Initialize() noexcept {
    if (globalAcquired_) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (auto acquired = AcquireCurlGlobal(); !acquired) {
        return acquired;
    }

    globalAcquired_ = true;
    multi_ = curl_multi_init();
    if (multi_ == nullptr) {
        Shutdown();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> CurlBackend::Add(CurlTransfer& transfer) noexcept {
    if (multi_ == nullptr || !transfer.initialized_ || transfer.backend_ != this ||
        transfer.attached_ || transfer.completed_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (curl_multi_add_handle(static_cast<CURLM*>(multi_), static_cast<CURL*>(transfer.easy_)) !=
        CURLM_OK) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    transfer.attached_ = true;
    return Result<void>::Success();
}

Result<void> CurlBackend::Remove(CurlTransfer& transfer) noexcept {
    if (multi_ == nullptr || transfer.backend_ != this || !transfer.attached_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (curl_multi_remove_handle(static_cast<CURLM*>(multi_), static_cast<CURL*>(transfer.easy_)) !=
        CURLM_OK) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    transfer.attached_ = false;
    return Result<void>::Success();
}

Result<void> CurlBackend::Perform() noexcept {
    int running = 0;
    return multi_ != nullptr &&
                   curl_multi_perform(static_cast<CURLM*>(multi_), &running) == CURLM_OK
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<void> CurlBackend::Wait(uint32 timeoutMs) noexcept {
    const int timeout = timeoutMs > static_cast<uint32>(NumericLimits<int>::Max())
                            ? NumericLimits<int>::Max()
                            : static_cast<int>(timeoutMs);
    return multi_ != nullptr && curl_multi_poll(static_cast<CURLM*>(multi_), nullptr, 0, timeout,
                                                nullptr) == CURLM_OK
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<void> CurlBackend::Wakeup() noexcept {
    return multi_ != nullptr && curl_multi_wakeup(static_cast<CURLM*>(multi_)) == CURLM_OK
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::DependencyFailed);
}

CurlTransfer* CurlBackend::TakeCompleted() noexcept {
    if (multi_ == nullptr) {
        return nullptr;
    }

    int remaining = 0;
    CURLMsg* message = curl_multi_info_read(static_cast<CURLM*>(multi_), &remaining);
    if (message == nullptr || message->msg != CURLMSG_DONE) {
        return nullptr;
    }

    CurlTransfer* transfer = nullptr;
    if (curl_easy_getinfo(message->easy_handle, CURLINFO_PRIVATE, &transfer) != CURLE_OK ||
        transfer == nullptr) {
        platform::Fatal("Curl transfer missing private context");
    }

    transfer->backendCode_ = static_cast<int32>(message->data.result);
    transfer->completed_ = true;
    if (message->data.result != CURLE_OK && transfer->error_ == ErrorCode::None) {
        transfer->error_ = ErrorCode::IoError;
    }

    // 상태 코드를 읽지 못하면 성공 + 상태 0으로 넘기지 않는다.
    long status = 0;
    if (curl_easy_getinfo(message->easy_handle, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK ||
        status < 0 || status > static_cast<long>(NumericLimits<int32>::Max())) {
        if (transfer->error_ == ErrorCode::None) {
            transfer->error_ = ErrorCode::DependencyFailed;
        }
    } else {
        transfer->statusCode_ = static_cast<int32>(status);
    }

    return transfer;
}

void CurlBackend::Shutdown() noexcept {
    if (liveTransfers_ != 0) {
        platform::Fatal("CurlBackend shutdown before transfer destruction");
    }

    if (multi_ != nullptr) {
        curl_multi_cleanup(static_cast<CURLM*>(multi_));
        multi_ = nullptr;
    }

    if (globalAcquired_) {
        ReleaseCurlGlobal();
        globalAcquired_ = false;
    }
}

} // namespace rocks::http::detail
