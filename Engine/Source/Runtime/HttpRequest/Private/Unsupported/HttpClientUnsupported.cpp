#include <HttpRequest/HttpClient.h>

namespace rocks::http {

HttpClient::HttpClient(Allocator& allocator) noexcept : allocator_(allocator) {
    // 전송 백엔드가 없어 두 칸을 쓰지 않는다(clang -Wunused-private-field).
    (void)allocator_;
    (void)state_;
}

HttpClient::~HttpClient() noexcept = default;

// 이 플랫폼에는 전송 백엔드가 없다(Initialize만 Unsupported — 나머지는 초기화 전 계약대로
// NotReady).
Result<void> HttpClient::Initialize(HttpClientOptions, Delegate<void()>) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<uint64> HttpClient::Submit(HttpRequest&&) noexcept {
    return Result<uint64>::Failure(ErrorCode::NotReady);
}

Result<void> HttpClient::Cancel(uint64) noexcept {
    return Result<void>::Failure(ErrorCode::NotReady);
}

Result<HttpCompletion> HttpClient::TryTakeCompletion() noexcept {
    return Result<HttpCompletion>::Failure(ErrorCode::NotReady);
}

void HttpClient::Shutdown() noexcept {
}

} // namespace rocks::http
