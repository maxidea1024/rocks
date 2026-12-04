#include "HttpCurlBackend.h"

#include <Platform/Fatal.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <curl/curl.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::http::detail {

CurlTransfer::CurlTransfer(Allocator& allocator, const HttpRequest& request, usize maxBodyBytes,
                           usize maxHeaderBytes) noexcept
    : allocator_(allocator), request_(request), maxBodyBytes_(maxBodyBytes),
      maxHeaderBytes_(maxHeaderBytes), url_(allocator), method_(allocator), body_(allocator),
      headers_(allocator) {
}

CurlTransfer::~CurlTransfer() noexcept {
    if (attached_) {
        platform::Fatal("CurlTransfer destroyed while attached to multi handle");
    }

    curl_easy_cleanup(static_cast<CURL*>(easy_));
    curl_slist_free_all(static_cast<curl_slist*>(requestHeaders_));
    if (backend_ != nullptr) {
        --backend_->liveTransfers_;
    }
}

Result<void> CurlTransfer::Initialize(CurlBackend& backend, uint32 connectTimeoutMs,
                                      uint32 timeoutMs) noexcept {
    if (initializeAttempted_ || backend.multi_ == nullptr || request_.Url().IsEmpty() ||
        connectTimeoutMs == 0 || timeoutMs == 0 ||
        connectTimeoutMs > static_cast<uint32>(NumericLimits<long>::Max()) ||
        timeoutMs > static_cast<uint32>(NumericLimits<long>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    initializeAttempted_ = true;
    backend_ = &backend;
    ++backend.liveTransfers_;

    auto copiedUrl = url_.TryAssign(request_.Url());
    if (!copiedUrl) {
        return copiedUrl;
    }

    auto copiedMethod = method_.TryAssign(request_.Method());
    if (!copiedMethod) {
        return copiedMethod;
    }

    const usize authority =
        url_.View().StartsWith("https://", StringComparison::IgnoreAsciiCase) ? 8 : 7;
    const char first = url_.CStr()[authority];
    if (first == '\0' || first == '/' || first == '?' || first == '#') {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // URL 구문과 authority를 확인하고 URL 안의 자격 증명은 받지 않는다.
    CURLU* parsed = curl_url();
    if (parsed == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    CURLUcode urlCode = curl_url_set(parsed, CURLUPART_URL, url_.CStr(), 0);
    char* host = nullptr;
    char* user = nullptr;
    char* password = nullptr;
    if (urlCode == CURLUE_OK) {
        urlCode = curl_url_get(parsed, CURLUPART_HOST, &host, 0);
    }

    const CURLUcode userCode = curl_url_get(parsed, CURLUPART_USER, &user, 0);
    const CURLUcode passwordCode = curl_url_get(parsed, CURLUPART_PASSWORD, &password, 0);
    const bool validUrl = urlCode == CURLUE_OK && host != nullptr && host[0] != '\0' &&
                          userCode == CURLUE_NO_USER && passwordCode == CURLUE_NO_PASSWORD;
    const bool urlOutOfMemory = urlCode == CURLUE_OUT_OF_MEMORY ||
                                userCode == CURLUE_OUT_OF_MEMORY ||
                                passwordCode == CURLUE_OUT_OF_MEMORY;
    curl_free(host);
    curl_free(user);
    curl_free(password);
    curl_url_cleanup(parsed);
    if (!validUrl) {
        return Result<void>::Failure(urlOutOfMemory ? ErrorCode::OutOfMemory
                                                    : ErrorCode::InvalidArgument);
    }

    if (method_.View() == "HEAD" && !request_.Body().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (usize index = 0; index < request_.Headers().Count(); ++index) {
        const HttpHeader& field = *request_.Headers().At(index);
        Array<char> line(allocator_);
        for (char byte : field.name.View()) {
            auto added = line.TryPushBack(byte);
            if (!added) {
                return added;
            }
        }

        // libcurl에서 "Name:"은 헤더 제거를 의미한다. 빈 값은 "Name;"로 전송한다.
        auto added = line.TryPushBack(field.value.IsEmpty() ? ';' : ':');
        if (!added) {
            return added;
        }

        for (uint8 byte : field.value) {
            added = line.TryPushBack(static_cast<char>(byte));
            if (!added) {
                return added;
            }
        }

        added = line.TryPushBack('\0');
        if (!added) {
            return added;
        }

        auto* list = curl_slist_append(static_cast<curl_slist*>(requestHeaders_), line.Data());
        if (list == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        requestHeaders_ = list;
    }

    CURL* easy = curl_easy_init();
    if (easy == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    easy_ = easy;

    // 하나라도 실패하면 전송을 시작하지 않는다. easy와 header 목록은 소멸자가 회수한다.
    CURLcode option = CURLE_OK;
    auto set = [&](CURLoption key, auto value) noexcept {
        if (option == CURLE_OK) {
            option = curl_easy_setopt(easy, key, value);
        }
    };
    set(CURLOPT_URL, url_.CStr());
    set(CURLOPT_PROTOCOLS_STR, "http,https");
    set(CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    set(CURLOPT_FOLLOWLOCATION, 0L);
    set(CURLOPT_NOSIGNAL, 1L);
    set(CURLOPT_SSL_VERIFYPEER, 1L);
    set(CURLOPT_SSL_VERIFYHOST, 2L);
    set(CURLOPT_NETRC, static_cast<long>(CURL_NETRC_IGNORED));
    set(CURLOPT_DISALLOW_USERNAME_IN_URL, 1L);
    set(CURLOPT_PROXY, "");
    set(CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(connectTimeoutMs));
    set(CURLOPT_TIMEOUT_MS, static_cast<long>(timeoutMs));
    set(CURLOPT_HTTPHEADER, static_cast<curl_slist*>(requestHeaders_));
    set(CURLOPT_WRITEFUNCTION, &CurlTransfer::WriteBody);
    set(CURLOPT_WRITEDATA, this);
    set(CURLOPT_HEADERFUNCTION, &CurlTransfer::WriteHeader);
    set(CURLOPT_HEADERDATA, this);
    set(CURLOPT_PRIVATE, this);

    const Span<const uint8> payload = request_.Body();
    if (method_.View() == "HEAD") {
        set(CURLOPT_NOBODY, 1L);
    } else if (!payload.IsEmpty() || method_.View() == "POST" || method_.View() == "PUT" ||
               method_.View() == "PATCH") {
        set(CURLOPT_POSTFIELDS,
            payload.IsEmpty() ? "" : reinterpret_cast<const char*>(payload.Data()));
        set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload.Size()));
    }

    set(CURLOPT_CUSTOMREQUEST, method_.CStr());

    if (option != CURLE_OK) {
        backendCode_ = static_cast<int>(option);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    initialized_ = true;
    return Result<void>::Success();
}

Result<void> CurlTransfer::SetTimeout(uint32 timeoutMs) noexcept {
    if (!initialized_ || attached_ || timeoutMs == 0 ||
        timeoutMs > static_cast<uint32>(NumericLimits<long>::Max())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const CURLcode result = curl_easy_setopt(static_cast<CURL*>(easy_), CURLOPT_TIMEOUT_MS,
                                             static_cast<long>(timeoutMs));
    if (result != CURLE_OK) {
        backendCode_ = static_cast<int>(result);
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<void>::Success();
}

usize CurlTransfer::Append(Array<uint8>& output, usize limit, char* data, usize size,
                           usize count) noexcept {
    if (size != 0 && count > MaxSize / size) {
        error_ = ErrorCode::Overflow;
        return 0;
    }

    const usize bytes = size * count;
    if (output.Size() > limit || bytes > limit - output.Size()) {
        error_ = ErrorCode::CapacityExceeded;
        return 0;
    }

    auto result = output.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(data), bytes));
    if (!result) {
        error_ = result.Error();
        return 0;
    }

    return bytes;
}

usize CurlTransfer::WriteBody(char* data, usize size, usize count, void* context) noexcept {
    auto& transfer = *static_cast<CurlTransfer*>(context);
    return transfer.Append(transfer.body_, transfer.maxBodyBytes_, data, size, count);
}

usize CurlTransfer::WriteHeader(char* data, usize size, usize count, void* context) noexcept {
    auto& transfer = *static_cast<CurlTransfer*>(context);
    return transfer.Append(transfer.headers_, transfer.maxHeaderBytes_, data, size, count);
}

Span<const uint8> CurlTransfer::Body() const noexcept {
    return body_.View();
}

Span<const uint8> CurlTransfer::RawHeaders() const noexcept {
    return headers_.View();
}

ErrorCode CurlTransfer::Error() const noexcept {
    return error_;
}

long CurlTransfer::StatusCode() const noexcept {
    return statusCode_;
}

int CurlTransfer::BackendCode() const noexcept {
    return backendCode_;
}

bool CurlTransfer::TimedOut() const noexcept {
    return backendCode_ == static_cast<int>(CURLE_OPERATION_TIMEDOUT);
}

Array<uint8> CurlTransfer::TakeBody() noexcept {
    return Move(body_);
}

Array<uint8> CurlTransfer::TakeRawHeaders() noexcept {
    return Move(headers_);
}

CurlBackend::~CurlBackend() noexcept {
    Shutdown();
}

Result<void> CurlBackend::Initialize() noexcept {
    if (globalInitialized_ || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    globalInitialized_ = true;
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

    transfer->backendCode_ = static_cast<int>(message->data.result);
    transfer->completed_ = true;
    if (message->data.result != CURLE_OK && transfer->error_ == ErrorCode::None) {
        transfer->error_ = ErrorCode::IoError;
    }

    (void)curl_easy_getinfo(message->easy_handle, CURLINFO_RESPONSE_CODE, &transfer->statusCode_);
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

    if (globalInitialized_) {
        curl_global_cleanup();
        globalInitialized_ = false;
    }
}

} // namespace rocks::http::detail
