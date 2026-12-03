#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/String.h>

namespace rocks::http {

// 디스크에서 읽은 한 HTTP 표현이다. headers에는 호출자가 선택한 캐시 메타데이터,
// body에는 전송된 바이트가 들어간다. revision은 조건부 갱신·삭제에 쓴다.
struct HttpCacheRecord {
    explicit HttpCacheRecord(Allocator& allocator) noexcept : headers(allocator), body(allocator) {
    }

    Array<uint8> headers;
    Array<uint8> body;
    uint64 storedUtcMs = 0;
    uint64 freshMs = 0;
    ContentHash revision;
};

// 여러 서비스와 프로세스가 같은 신뢰된 로컬 디렉터리를 공유할 수 있는 바이트 저장소.
// key는 호출자가 구성한 표현 식별자다. 인증 사용자·요청 헤더에 따라 다른 응답을
// 같은 키로 조회하지 않도록 호출자가 격리한다. 디스크에는 키의 BLAKE3 해시만 쓴다.
// HTTP 저장 정책 및 검증자의 해석은 호출자에게 있다. headers에 비밀 헤더를 넣지 않는다.
//
// Initialize는 경로를 복사한다. 이후 메서드는 동기 I/O이므로 소유한 작업 스레드에서
// 호출한다. 병렬 호출에는 스레드 간 사용 가능한 allocator가 필요하다. 서비스·레코드
// 및 진행 중인 모든 호출보다 allocator가 오래 살아야 한다.
class ROCKS_HTTPCACHE_API HttpDiskCache {
public:
    explicit HttpDiskCache(Allocator& allocator) noexcept : directory_(allocator) {
    }

    HttpDiskCache(const HttpDiskCache&) = delete;
    HttpDiskCache& operator=(const HttpDiskCache&) = delete;

    // directory 아래 전용 서브디렉터리를 사용한다. 계정·프로젝트마다 별도 경로를 지정한다.
    // maxDiskBytes는 게시된 레코드 파일 합계의 한도다. 교체 중 임시 파일 한 개를 추가로 쓴다.
    Result<void> Initialize(StringView directory, uint64 maxDiskBytes, usize maxBodyBytes,
                            usize maxHeaderBytes = 256 * 1024) noexcept;

    // 키·버전·길이·내용의 체크섬이 맞지 않는 파일은 NotFound다.
    Result<HttpCacheRecord> Read(StringView key) const noexcept;

    // expectedRevision은 Read에서 얻은 값이다. 현재 파일의 revision이 달라졌거나
    // 없어졌다면 StaleHandle이다. nullptr은 기존 값과 관계없이 교체·삭제한다.
    Result<void> Write(StringView key, Span<const uint8> headers, Span<const uint8> body,
                       uint64 storedUtcMs, uint64 freshMs,
                       const ContentHash* expectedRevision = nullptr) const noexcept;
    // 조회 당시 누락·손상이었던 항목을 게시한다. 먼저 도착한 정상 응답은 보존한다.
    Result<void> WriteIfAbsent(StringView key, Span<const uint8> headers, Span<const uint8> body,
                               uint64 storedUtcMs, uint64 freshMs) const noexcept;
    Result<void> Remove(StringView key,
                        const ContentHash* expectedRevision = nullptr) const noexcept;

    // 전용 저장소가 게시한 일반 레코드와 중단된 임시 파일을 삭제한다.
    // 빈 저장소도 성공한다. 삭제 중 오류가 발생하면 일부 파일만 지워졌을 수 있으며 재시도할 수
    // 있다.
    Result<void> Clear() const noexcept;

private:
    Result<void> WriteRecord(StringView key, Span<const uint8> headers, Span<const uint8> body,
                             uint64 storedUtcMs, uint64 freshMs,
                             const ContentHash* expectedRevision,
                             bool requireMissing) const noexcept;

    String directory_;
    uint64 maxDiskBytes_ = 0;
    usize maxBodyBytes_ = 0;
    usize maxHeaderBytes_ = 0;
};

} // namespace rocks::http
