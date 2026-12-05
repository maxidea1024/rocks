#include "AppleHttpBackend.h"

#include "../HttpRequestLog.h"

#include <Core/Diagnostics/Log.h>
#include <HttpRequest/HttpSyntax.h>
#include <Platform/Fatal.h>

#import <Foundation/Foundation.h>

// 세션 delegate다. 세션이 delegate를 무효화될 때까지 붙잡으므로 backend 포인터와 잠금을 여기에
// 둔다(backend가 먼저 사라져도 늦게 오는 콜백은 owner가 비어 아무것도 하지 않는다).
@interface RocksHttpSessionDelegate : NSObject <NSURLSessionDataDelegate> {
@public
    rocks::platform::Mutex gate;
    rocks::http::detail::AppleHttpBackend* owner;
}
@end

namespace rocks::http::detail {

namespace {

// NSURLSession 시한은 초 단위다.
constexpr double MillisecondsPerSecond = 1000.0;

RocksHttpSessionDelegate* DelegateOf(void* delegate) noexcept {
    return static_cast<RocksHttpSessionDelegate*>(delegate);
}

NSString* MakeString(StringView text) noexcept {
    return [[[NSString alloc] initWithBytes:text.Data()
                                     length:text.ByteCount()
                                   encoding:NSUTF8StringEncoding] autorelease];
}

} // namespace

// --- AppleHttpBackend ---

AppleHttpBackend::~AppleHttpBackend() noexcept {
    Shutdown();
}

Result<void> AppleHttpBackend::Initialize() noexcept {
    if (session_ != nullptr) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    @autoreleasepool {
        // 쿠키·자격 증명·HTTP 캐시를 쓰지 않는다(CurlTransfer처럼 요청이 준 헤더만 보낸다 —
        // 응답 캐시는 HttpCache 모듈 몫이다). 프록시는 CurlTransfer와 같이 쓰지 않는다.
        NSURLSessionConfiguration* configuration =
            [NSURLSessionConfiguration ephemeralSessionConfiguration];
        configuration.HTTPCookieStorage = nil;
        configuration.HTTPShouldSetCookies = NO;
        configuration.URLCredentialStorage = nil;
        configuration.URLCache = nil;
        configuration.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        configuration.connectionProxyDictionary = @{};
        configuration.HTTPMaximumConnectionsPerHost = 16;

        NSOperationQueue* queue = [[NSOperationQueue alloc] init];
        queue.maxConcurrentOperationCount = 1;
        queue.name = @"HttpRequest";
        RocksHttpSessionDelegate* delegate = [[RocksHttpSessionDelegate alloc] init];
        delegate->owner = this;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:configuration
                                                              delegate:delegate
                                                         delegateQueue:queue];
        [queue release];
        if (session == nil) {
            [delegate release];
            Log::Error(LogHttpRequest, "The NSURLSession could not be created");
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        session_ = [session retain];
        delegate_ = delegate;
    }

    return Result<void>::Success();
}

Result<void> AppleHttpBackend::Add(AppleHttpTransfer& transfer) noexcept {
    if (session_ == nullptr || transfer.backend_ != this || !transfer.initialized_ ||
        transfer.attached_ || transfer.completed_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    @autoreleasepool {
        NSURLSession* session = static_cast<NSURLSession*>(session_);
        NSURLSessionDataTask* task =
            [session dataTaskWithRequest:static_cast<NSMutableURLRequest*>(transfer.urlRequest_)];
        if (task == nil) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        transfer.task_ = [task retain];
        RocksHttpSessionDelegate* delegate = DelegateOf(delegate_);
        {
            platform::LockGuard lock(delegate->gate);
            transfer.nextAttached_ = attached_;
            attached_ = &transfer;
            transfer.attached_ = true;
        }

        [task resume];
    }

    return Result<void>::Success();
}

Result<void> AppleHttpBackend::Remove(AppleHttpTransfer& transfer) noexcept {
    if (transfer.backend_ != this || !transfer.attached_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RocksHttpSessionDelegate* delegate = DelegateOf(delegate_);
    {
        // 잠금 뒤에는 delegate가 이 transfer를 찾지 못한다(늦은 콜백은 버려진다).
        platform::LockGuard lock(delegate->gate);
        AppleHttpTransfer** cursor = &attached_;
        while (*cursor != nullptr && *cursor != &transfer) {
            cursor = &(*cursor)->nextAttached_;
        }

        if (*cursor == nullptr) {
            platform::Fatal("HTTP transfer is not attached to this backend");
        }

        *cursor = transfer.nextAttached_;
        transfer.nextAttached_ = nullptr;
        if (transfer.completed_) {
            AppleHttpTransfer** completed = &completedHead_;
            AppleHttpTransfer* previous = nullptr;
            while (*completed != nullptr && *completed != &transfer) {
                previous = *completed;
                completed = &(*completed)->nextCompleted_;
            }

            if (*completed != nullptr) {
                *completed = transfer.nextCompleted_;
                if (completedTail_ == &transfer) {
                    completedTail_ = previous;
                }
            }
        }

        transfer.nextCompleted_ = nullptr;
        transfer.attached_ = false;
    }

    @autoreleasepool {
        NSURLSessionDataTask* task = static_cast<NSURLSessionDataTask*>(transfer.task_);
        if (!transfer.completed_) {
            [task cancel];
        }

        [task release];
        transfer.task_ = nullptr;
    }

    return Result<void>::Success();
}

Result<void> AppleHttpBackend::Perform() noexcept {
    return session_ != nullptr ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<void> AppleHttpBackend::Wait(uint32 timeoutMs) noexcept {
    const platform::WaitResult waited = wake_.Wait(timeoutMs);
    wake_.Reset();
    return waited == platform::WaitResult::Signaled || waited == platform::WaitResult::TimedOut
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<void> AppleHttpBackend::Wakeup() noexcept {
    wake_.Signal();
    return Result<void>::Success();
}

AppleHttpTransfer* AppleHttpBackend::TakeCompleted() noexcept {
    if (delegate_ == nullptr) {
        return nullptr;
    }

    platform::LockGuard lock(DelegateOf(delegate_)->gate);
    AppleHttpTransfer* transfer = completedHead_;
    if (transfer != nullptr) {
        completedHead_ = transfer->nextCompleted_;
        if (completedHead_ == nullptr) {
            completedTail_ = nullptr;
        }

        transfer->nextCompleted_ = nullptr;
    }

    return transfer;
}

void AppleHttpBackend::Shutdown() noexcept {
    if (session_ == nullptr) {
        return;
    }

    if (liveTransfers_ != 0) {
        platform::Fatal("AppleHttpBackend shut down with live transfers");
    }

    RocksHttpSessionDelegate* delegate = DelegateOf(delegate_);
    {
        platform::LockGuard lock(delegate->gate);
        delegate->owner = nullptr;
    }

    @autoreleasepool {
        NSURLSession* session = static_cast<NSURLSession*>(session_);
        [session invalidateAndCancel];
        [session release];
        [delegate release];
    }

    session_ = nullptr;
    delegate_ = nullptr;
}

AppleHttpTransfer* AppleHttpBackend::FindLocked(const void* task) noexcept {
    for (AppleHttpTransfer* transfer = attached_; transfer != nullptr;
         transfer = transfer->nextAttached_) {
        if (transfer->task_ == task) {
            return transfer;
        }
    }

    return nullptr;
}

void AppleHttpBackend::CompleteLocked(AppleHttpTransfer& transfer) noexcept {
    if (transfer.completed_) {
        return;
    }

    transfer.completed_ = true;
    if (completedTail_ != nullptr) {
        completedTail_->nextCompleted_ = &transfer;
    } else {
        completedHead_ = &transfer;
    }

    completedTail_ = &transfer;
    wake_.Signal();
}

// --- AppleHttpTransfer ---

AppleHttpTransfer::AppleHttpTransfer(Allocator& allocator, const HttpRequest& request,
                                     usize maxBodyBytes, usize maxHeaderBytes) noexcept
    : request_(request), maxBodyBytes_(maxBodyBytes), maxHeaderBytes_(maxHeaderBytes),
      body_(allocator), headers_(allocator) {
}

AppleHttpTransfer::~AppleHttpTransfer() noexcept {
    if (attached_) {
        platform::Fatal("AppleHttpTransfer destroyed while attached to its session");
    }

    @autoreleasepool {
        [static_cast<NSMutableURLRequest*>(urlRequest_) release];
        [static_cast<NSURLSessionDataTask*>(task_) release];
    }

    if (backend_ != nullptr) {
        --backend_->liveTransfers_;
    }
}

Result<void> AppleHttpTransfer::Initialize(AppleHttpBackend& backend, uint32 connectTimeoutMs,
                                           uint32 timeoutMs) noexcept {
    if (initializeAttempted_ || backend.session_ == nullptr || request_.Url().IsEmpty() ||
        connectTimeoutMs == 0 || timeoutMs == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    initializeAttempted_ = true;
    backend_ = &backend;
    ++backend.liveTransfers_;

    const StringView url = request_.Url();
    const usize authority = HttpSchemeLength(url);
    if (authority == 0 || authority >= url.ByteCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const char first = url.Data()[authority];
    if (first == '/' || first == '?' || first == '#') {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView method = request_.Method();
    if (method == "HEAD" && !request_.Body().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    @autoreleasepool {
        // URL 구문과 authority를 확인하고 URL 안의 자격 증명은 받지 않는다(CurlTransfer와 같다).
        NSString* text = MakeString(url);
        NSURL* parsed = text != nil ? [NSURL URLWithString:text] : nil;
        NSURLComponents* components = parsed != nil ? [NSURLComponents componentsWithURL:parsed
                                                                 resolvingAgainstBaseURL:NO]
                                                    : nil;
        if (components == nil || [components.host length] == 0 || components.user != nil ||
            components.password != nil) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:parsed];
        NSString* verb = MakeString(method);
        if (request == nil || verb == nil) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        request.HTTPMethod = verb;
        request.timeoutInterval = timeoutMs / MillisecondsPerSecond;
        request.HTTPShouldHandleCookies = NO;
        request.cachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        bool encoding = false;
        for (usize index = 0; index < request_.Headers().Count(); ++index) {
            const HttpHeader& field = *request_.Headers().At(index);
            NSString* name = MakeString(field.name.View());
            NSString* value =
                [[[NSString alloc] initWithBytes:field.value.Data()
                                          length:field.value.Size()
                                        encoding:NSISOLatin1StringEncoding] autorelease];
            if (name == nil || value == nil) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            encoding =
                encoding || [name caseInsensitiveCompare:@"Accept-Encoding"] == NSOrderedSame;
            [request addValue:value forHTTPHeaderField:name];
        }

        // NSURLSession은 Accept-Encoding을 스스로 붙이고 본문을 풀어 버린다. libcurl처럼 받은
        // 바이트 그대로 주도록 요청이 정하지 않았으면 identity를 보낸다.
        if (!encoding) {
            [request setValue:@"identity" forHTTPHeaderField:@"Accept-Encoding"];
        }

        const Span<const uint8> payload = request_.Body();
        if (!payload.IsEmpty() || method == "POST" || method == "PUT" || method == "PATCH") {
            request.HTTPBody = [NSData dataWithBytes:payload.Data() length:payload.Size()];
        }

        urlRequest_ = [request retain];
    }

    initialized_ = true;
    return Result<void>::Success();
}

Result<void> AppleHttpTransfer::SetTimeout(uint32 timeoutMs) noexcept {
    if (!initialized_ || attached_ || timeoutMs == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    static_cast<NSMutableURLRequest*>(urlRequest_).timeoutInterval =
        timeoutMs / MillisecondsPerSecond;
    return Result<void>::Success();
}

bool AppleHttpTransfer::Append(Array<uint8>& output, usize limit,
                               Span<const uint8> bytes) noexcept {
    if (output.Size() > limit || bytes.Size() > limit - output.Size()) {
        error_ = ErrorCode::CapacityExceeded;
        return false;
    }

    auto result = output.TryAppend(bytes);
    if (!result) {
        error_ = result.Error();
        return false;
    }

    return true;
}

bool AppleHttpTransfer::ReceiveResponse(const void* raw) noexcept {
    NSURLResponse* response = static_cast<NSURLResponse*>(raw);
    if (![response isKindOfClass:[NSHTTPURLResponse class]]) {
        error_ = ErrorCode::IoError;
        return false;
    }

    NSHTTPURLResponse* http = static_cast<NSHTTPURLResponse*>(response);
    statusCode_ = static_cast<int32>(http.statusCode);
    // 상태 줄과 필드를 원본 모양으로 다시 만든다(NSURLSession은 같은 이름 필드를 ", "로 합친다).
    headers_.Clear();
    char status[32];
    const int length = snprintf(status, sizeof(status), "HTTP/1.1 %d\r\n", statusCode_);
    if (length <= 0 || !Append(headers_, maxHeaderBytes_,
                               Span<const uint8>(reinterpret_cast<const uint8*>(status),
                                                 static_cast<usize>(length)))) {
        return false;
    }

    __block bool stored = true;
    [http.allHeaderFields enumerateKeysAndObjectsUsingBlock:^(id key, id value, BOOL* stop) {
      NSString* line = [NSString stringWithFormat:@"%@: %@\r\n", key, value];
      NSData* bytes = [line dataUsingEncoding:NSUTF8StringEncoding];
      if (bytes == nil ||
          !Append(headers_, maxHeaderBytes_,
                  Span<const uint8>(static_cast<const uint8*>(bytes.bytes), bytes.length))) {
          stored = false;
          *stop = YES;
      }
    }];
    if (!stored) {
        return false;
    }

    constexpr uint8 end[] = {'\r', '\n'};
    return Append(headers_, maxHeaderBytes_, Span<const uint8>(end, sizeof(end)));
}

bool AppleHttpTransfer::ReceiveData(const void* raw) noexcept {
    NSData* data = static_cast<NSData*>(raw);
    __block bool stored = true;
    [data enumerateByteRangesUsingBlock:^(const void* bytes, NSRange range, BOOL* stop) {
      if (!Append(body_, maxBodyBytes_,
                  Span<const uint8>(static_cast<const uint8*>(bytes), range.length))) {
          stored = false;
          *stop = YES;
      }
    }];
    return stored;
}

void AppleHttpTransfer::ReceiveCompletion(const void* raw) noexcept {
    NSError* error = static_cast<NSError*>(raw);
    if (error == nil) {
        return;
    }

    backendCode_ = static_cast<int32>(error.code);
    // 한도 초과로 스스로 취소했으면 그 오류를 둔다.
    if (error_ != ErrorCode::None) {
        return;
    }

    error_ = ErrorCode::IoError;
    timedOut_ = [error.domain isEqualToString:NSURLErrorDomain] && error.code == NSURLErrorTimedOut;
}

Span<const uint8> AppleHttpTransfer::Body() const noexcept {
    return body_.View();
}

Span<const uint8> AppleHttpTransfer::RawHeaders() const noexcept {
    return headers_.View();
}

ErrorCode AppleHttpTransfer::Error() const noexcept {
    return error_;
}

int32 AppleHttpTransfer::StatusCode() const noexcept {
    return statusCode_;
}

int32 AppleHttpTransfer::BackendCode() const noexcept {
    return backendCode_;
}

bool AppleHttpTransfer::TimedOut() const noexcept {
    return timedOut_;
}

Array<uint8> AppleHttpTransfer::TakeBody() noexcept {
    return Move(body_);
}

Array<uint8> AppleHttpTransfer::TakeRawHeaders() noexcept {
    return Move(headers_);
}

} // namespace rocks::http::detail

using rocks::http::detail::AppleHttpTransfer;

@implementation RocksHttpSessionDelegate

// 리다이렉트는 따라가지 않고 3xx 응답을 그대로 준다(CurlTransfer FOLLOWLOCATION 끔).
- (void)URLSession:(NSURLSession*)session
                          task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response
                    newRequest:(NSURLRequest*)request
             completionHandler:(void (^)(NSURLRequest*))completionHandler {
    (void)session;
    (void)task;
    (void)response;
    (void)request;
    completionHandler(nil);
}

- (void)URLSession:(NSURLSession*)session
              dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveResponse:(NSURLResponse*)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler {
    (void)session;
    bool allow = true;
    {
        rocks::platform::LockGuard lock(gate);
        AppleHttpTransfer* transfer = owner != nullptr ? owner->FindLocked(dataTask) : nullptr;
        if (transfer != nullptr) {
            allow = transfer->ReceiveResponse(response);
        }
    }

    completionHandler(allow ? NSURLSessionResponseAllow : NSURLSessionResponseCancel);
}

- (void)URLSession:(NSURLSession*)session
          dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveData:(NSData*)data {
    (void)session;
    bool keep = true;
    {
        rocks::platform::LockGuard lock(gate);
        AppleHttpTransfer* transfer = owner != nullptr ? owner->FindLocked(dataTask) : nullptr;
        if (transfer != nullptr) {
            keep = transfer->ReceiveData(data);
        }
    }

    if (!keep) {
        [dataTask cancel];
    }
}

- (void)URLSession:(NSURLSession*)session
                    task:(NSURLSessionTask*)task
    didCompleteWithError:(NSError*)error {
    (void)session;
    rocks::platform::LockGuard lock(gate);
    AppleHttpTransfer* transfer = owner != nullptr ? owner->FindLocked(task) : nullptr;
    if (transfer != nullptr) {
        transfer->ReceiveCompletion(error);
        owner->CompleteLocked(*transfer);
    }
}

@end
