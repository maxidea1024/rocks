#pragma once

#include <Core/Text/StringView.h>

namespace rocks::image {

// 원격 이미지 서비스 기본값이다(게임·에디터 UI의 썸네일·배너 규모).
inline constexpr uint64 RemoteImageDefaultMaxDiskBytes = 256 * 1024 * 1024;
inline constexpr uint32 RemoteImageDefaultMaxEntries = 32;
inline constexpr uint32 RemoteImageDefaultMaxTransfers = 4;
inline constexpr uint32 RemoteImageDefaultDecodeWorkers = 2;
inline constexpr uint32 RemoteImageDefaultMaxDimension = 4096;
inline constexpr usize RemoteImageDefaultMaxEncodedBytes = 8 * 1024 * 1024;
inline constexpr uint64 RemoteImageDefaultMaxPixelBytes = 32 * 1024 * 1024;
inline constexpr uint64 RemoteImageDefaultDecodeBudgetBytes = 128 * 1024 * 1024;

// RemoteImageService::Initialize 옵션이다. 0인 한도는 InvalidArgument다(maxOutputDimension 제외).
struct RemoteImageOptions {
    // 저장 경로는 Initialize에서 복사한다. 빈 경로에서는 메모리 캐시만 사용한다.
    // 인증 주체나 프로필을 전환할 때에는 별도 디렉터리를 사용한다.
    StringView cacheDirectory;
    // 디스크 캐시 레코드 합계 상한이다.
    uint64 maxDiskBytes = RemoteImageDefaultMaxDiskBytes;
    // 동시에 보관하는 이미지(진행 중·완료 캐시) 수와 동시 전송 수다(maxTransfers ≤ maxEntries).
    uint32 maxEntries = RemoteImageDefaultMaxEntries;
    uint32 maxTransfers = RemoteImageDefaultMaxTransfers;
    // 디코드 작업 스레드 수다(디스크 캐시 IO는 별도 스레드 하나 — 큰 디코드가 캐시 작업을 막지
    // 않는다).
    uint32 decodeWorkers = RemoteImageDefaultDecodeWorkers;
    // 원본 이미지 변의 상한이다(넘으면 디코드가 CapacityExceeded).
    uint32 maxDimension = RemoteImageDefaultMaxDimension;
    // 표시용 축소의 긴 변 상한이다. 0이면 원본 크기를 유지하고, 확대하지 않는다.
    // 워커에서 알파를 고려한 영역 평균으로 축소하며 원본 디코드 제한은 별도로 적용한다.
    uint32 maxOutputDimension = 0;
    // 응답 본문(인코딩된 이미지)·디코드한 픽셀 하나·디코드 동시 메모리 예산의 상한이다.
    usize maxEncodedBytes = RemoteImageDefaultMaxEncodedBytes;
    uint64 maxPixelBytes = RemoteImageDefaultMaxPixelBytes;
    uint64 decodeBudgetBytes = RemoteImageDefaultDecodeBudgetBytes;
};

} // namespace rocks::image
