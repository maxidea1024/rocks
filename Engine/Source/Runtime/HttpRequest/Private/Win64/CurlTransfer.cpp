#include "CurlTransfer.h"

#include "CurlBackend.h"

#include <HttpRequest/HttpSyntax.h>
#include <Platform/Fatal.h>

#include <Platform/Win64/WindowsHeadersBegin.h>
#include <curl/curl.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::http::detail {

namespace {

// libcurl 옵션 값이다(켜기·끄기, 호스트 이름 검증 수준 2 = 인증서 이름 일치 필수).
constexpr long CurlEnabled = 1L;
constexpr long CurlDisabled = 0L;
constexpr long CurlVerifyHostName = 2L;

} // namespace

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

    const usize authority = HttpSchemeLength(url_.View());
    if (authority == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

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
    set(CURLOPT_FOLLOWLOCATION, CurlDisabled);
    set(CURLOPT_NOSIGNAL, CurlEnabled);
    set(CURLOPT_SSL_VERIFYPEER, CurlEnabled);
    set(CURLOPT_SSL_VERIFYHOST, CurlVerifyHostName);
    // 인증서 폐기 검사는 닿을 때만 한다(Schannel 기본은 CRL·OCSP에 닿지 못하면 실패 — 오프라인·
    // 방화벽 환경에서 HTTPS 전체가 막힌다. UE는 OpenSSL 자체 인증서 묶음으로 폐기 검사를 하지
    // 않는다. Docs/Design/Networking/HttpRequest.ko.md 5절).
    set(CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_REVOKE_BEST_EFFORT));
    set(CURLOPT_DISALLOW_USERNAME_IN_URL, CurlEnabled);
    set(CURLOPT_NETRC, static_cast<long>(CURL_NETRC_IGNORED));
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
        set(CURLOPT_NOBODY, CurlEnabled);
    } else if (!payload.IsEmpty() || method_.View() == "POST" || method_.View() == "PUT" ||
               method_.View() == "PATCH") {
        set(CURLOPT_POSTFIELDS,
            payload.IsEmpty() ? "" : reinterpret_cast<const char*>(payload.Data()));
        set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(payload.Size()));
    }

    set(CURLOPT_CUSTOMREQUEST, method_.CStr());

    if (option != CURLE_OK) {
        backendCode_ = static_cast<int32>(option);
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
        backendCode_ = static_cast<int32>(result);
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

int32 CurlTransfer::StatusCode() const noexcept {
    return statusCode_;
}

int32 CurlTransfer::BackendCode() const noexcept {
    return backendCode_;
}

bool CurlTransfer::TimedOut() const noexcept {
    return backendCode_ == static_cast<int32>(CURLE_OPERATION_TIMEDOUT);
}

Array<uint8> CurlTransfer::TakeBody() noexcept {
    return Move(body_);
}

Array<uint8> CurlTransfer::TakeRawHeaders() noexcept {
    return Move(headers_);
}

} // namespace rocks::http::detail
