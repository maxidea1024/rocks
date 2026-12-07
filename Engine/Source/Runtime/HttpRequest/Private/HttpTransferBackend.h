#pragma once

#include <Base/Compiler.h>

// HttpClient 작업 스레드(HttpClientWorker.cpp)가 쓰는 전송
// 백엔드다(Docs/Design/Networking/HttpRequest.ko.md 5절).
// - HttpTransferBackend: Initialize·Add·Remove·Perform·Wait·Wakeup·TakeCompleted·Shutdown
// - HttpTransfer: (allocator, request, maxBody, maxHeader) 생성, Initialize(backend, connectMs,
//   timeoutMs)·SetTimeout·Error·StatusCode·BackendCode·TimedOut·TakeBody·TakeRawHeaders
// Windows x64·macOS·Android 모두 libcurl multi다(UE FCurlHttpManager처럼 플랫폼 공용 — TLS만
// Windows는 Schannel, macOS·Android는 Mbed TLS). HttpRequest.Build.cs가 백엔드 없는 플랫폼은
// Private/Unsupported를 빌드한다.

#include "Curl/CurlBackend.h"

namespace rocks::http::detail {
using HttpTransferBackend = CurlBackend;
using HttpTransfer = CurlTransfer;
} // namespace rocks::http::detail
