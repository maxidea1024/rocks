#pragma once

#include <Base/Compiler.h>

// HttpClient 작업 스레드(HttpClientWorker.cpp)가 쓰는 플랫폼 전송 백엔드다. 백엔드마다 같은 모양의
// 두 형식을 둔다(Docs/Design/Networking/HttpRequest.ko.md 5절).
// - HttpTransferBackend: Initialize·Add·Remove·Perform·Wait·Wakeup·TakeCompleted·Shutdown
// - HttpTransfer: (allocator, request, maxBody, maxHeader) 생성, Initialize(backend, connectMs,
//   timeoutMs)·SetTimeout·Error·StatusCode·BackendCode·TimedOut·TakeBody·TakeRawHeaders
// Windows는 libcurl multi, macOS는 NSURLSession(UE FAppleHttp와 같은 OS 전송)이다.

#if ROCKS_PLATFORM_WINDOWS
#include "Win64/CurlBackend.h"

namespace rocks::http::detail {
using HttpTransferBackend = CurlBackend;
using HttpTransfer = CurlTransfer;
} // namespace rocks::http::detail
#elif ROCKS_PLATFORM_MAC
#include "Mac/AppleHttpBackend.h"

namespace rocks::http::detail {
using HttpTransferBackend = AppleHttpBackend;
using HttpTransfer = AppleHttpTransfer;
} // namespace rocks::http::detail
#else
#error "This platform has no HTTP transfer backend; HttpRequest.Build.cs builds Private/Unsupported"
#endif
