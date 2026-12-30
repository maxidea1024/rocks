#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>

namespace rocks::http {

// 익명 GET 캐시의 저장 및 재사용 정책이다. 저장 키는 URL과 Accept·Accept-Language의
// 존재 여부 및 값 전체를 포함해야 한다. 이 두 헤더에 대한 Vary를 지원한다.
// etag·lastModified는 입력 헤더 버퍼를 빌린다. 저장하거나 요청 수명을 넘기려면 복사한다.
struct HttpCachePolicy {
    bool storable = false;
    uint64 freshMs = 0;
    StringView etag;
    StringView lastModified;
};

// 원본 응답 헤더(상태 줄과 중간 1xx 블록 포함)를 검사한다. 시각은 Unix UTC 밀리초,
// 경과 시간은 요청 시작부터 수신까지 단조 시계로 잰 밀리초다. no-cache는 저장해도
// 매번 재검증하며, private·no-store·지원하지 않는 Vary·Set-Cookie 응답은 보관하지 않는다.
// 무효한 Expires는 이미 만료로 보고(max-age가 있으면 무시), Pragma: no-cache는 Cache-Control이
// 없을 때만 no-cache로 본다. s-maxage는 공유 캐시 전용이라 무시한다(RFC 9111 5.2.2.10·5.3·5.4).
//
// 사용 예:
//   const auto policy = InspectCacheResponse(completion.rawHeaders.View(), nowUtcMs, elapsedMs);
//   if (policy.storable) { /* MakeStoredCacheHeaders → HttpDiskCache::Write */ }
ROCKS_HTTPCACHE_API HttpCachePolicy InspectCacheResponse(Span<const uint8> headers200,
                                                         uint64 receivedUtcMs,
                                                         uint64 requestElapsedMs) noexcept;

// 200 응답의 freshness·validator·지원 Vary·Content-Type/Language/Encoding을 보관한다.
// 디스크용으로 걸러낸 헤더이며 본문 길이는 실제 저장된 바이트 수로 결정한다.
// 아래 두 함수 모두 실패하면 out을 그대로 둔다. out과 입력 버퍼는 같아도 된다.
ROCKS_HTTPCACHE_API Result<void> MakeStoredCacheHeaders(Span<const uint8> headers200,
                                                        Array<uint8>& out) noexcept;

// 동일한 단일 저장본에 조건부 GET을 보낸 호출자만 사용한다. ETag가 있으면
// If-None-Match를 우선하며, 없으면 If-Modified-Since를 사용한다. 304가 validator를 보내면 저장본과
// 일치해야 하고, 하나도 보내지 않으면 그 저장본의 답으로 받아들인다. 일치하지 않거나 저장 정책을
// 읽을 수 없으면 StaleHandle이며 호출자는 본문을 새로 받아야 한다.
// 반환 헤더를 InspectCacheResponse에 304의 수신 시각과 경과 시간으로 전달한다.
ROCKS_HTTPCACHE_API Result<void> MergeValidatedCacheHeaders(Span<const uint8> stored200,
                                                            Span<const uint8> received304,
                                                            Array<uint8>& out) noexcept;

} // namespace rocks::http
