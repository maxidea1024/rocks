#include <HttpRequest/HttpClient.h>

namespace rocks::http {

HttpClient::HttpClient(Allocator& allocator) noexcept : allocator_(allocator) {
}

HttpClient::~HttpClient() noexcept = default;

Result<void> HttpClient::Initialize(HttpClientOptions) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<uint64> HttpClient::Submit(HttpRequest&&) noexcept {
    return Result<uint64>::Failure(ErrorCode::Unsupported);
}

Result<void> HttpClient::Cancel(uint64) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<HttpCompletion> HttpClient::TryTakeCompletion() noexcept {
    return Result<HttpCompletion>::Failure(ErrorCode::Unsupported);
}

void HttpClient::Shutdown() noexcept {
}

} // namespace rocks::http
