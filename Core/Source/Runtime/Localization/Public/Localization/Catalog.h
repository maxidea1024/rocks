#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Platform/Sync.h>

namespace rocks {

using TextId = Guid;

namespace detail {
struct CatalogAccess;
struct CatalogData;
class TextResolver;
} // namespace detail

// Create 호출 동안만 빌리는 입력이다. snapshot은 모든 번역 byte를 독립 소유한다.
struct CatalogEntry {
    TextId id;
    uint64 sourceRevision = 0;
    StringView translation;
    // 확정 전 번역이면 참이다(미리보기에만 보이는 번역 — Docs/Design/Localization 7.8절). 해석은
    // 이 번역을 그대로 쓰고 unacceptedTranslations를 센다(키 보기의 "unaccepted").
    bool unaccepted = false;
};

// catalog 하나의 항목 수와 전체 byte(번역 + culture)의 하드 상한이다(Docs/Design/Localization
// 7.6절). CatalogLimits의 기본값이며 이보다 큰 한도는 Create가 InvalidArgument로 거부한다.
inline constexpr usize MaxCatalogEntries = 1024 * 1024;
inline constexpr usize MaxCatalogBytes = 256 * 1024 * 1024;

struct CatalogLimits {
    usize maxEntries = MaxCatalogEntries;
    usize maxTotalBytes = MaxCatalogBytes;
};

// 불변 번역 데이터의 이동 전용 공유 소유권이다. Clone은 명시적으로 보존 횟수를 늘린다.
// 서로 다른 래퍼의 Clone/Reset/읽기는 동시 사용 가능하다. 동일 래퍼의 변경은 동기화한다.
// 데이터는 Localization의 문구 allocator(프로세스 수명 — Docs/Design/Localization 4.8절)에 둔다.
// culture와 revision은 자동 정규화하지 않는 opaque identity다. 전역 locale을 사용하지 않는다.
class ROCKS_LOCALIZATION_API CatalogSnapshot {
public:
    CatalogSnapshot() noexcept = default;
    CatalogSnapshot(CatalogSnapshot&&) noexcept;
    CatalogSnapshot& operator=(CatalogSnapshot&&) noexcept;
    CatalogSnapshot(const CatalogSnapshot&) = delete;
    CatalogSnapshot& operator=(const CatalogSnapshot&) = delete;
    ~CatalogSnapshot() noexcept;

    // 빈/잘못된 UTF-8 culture, revision=0, entry id/revision=0, 잘못된 UTF-8 번역은
    // InvalidArgument, byte 합이 usize를 넘으면 Overflow, 중복 id는 AlreadyExists다. 항목마다의
    // 검사를 모두 마친 뒤 중복을 본다(중복과 다른 오류가 함께 있으면 다른 오류). 입력 순서는
    // 상관없다 — TextId 순으로 정렬해 번역 byte를 한 덩어리로
    // 보관하고 해석은 이진 탐색으로 찾는다(7.6절). 한도가 MaxCatalogEntries·MaxCatalogBytes를
    // 넘으면 InvalidArgument, 입력이 한도를 넘으면 CapacityExceeded다.
    // 입력 수명은 이 호출까지면 충분하다. 실패는 게시된 snapshot이나 입력을 변경하지 않는다.
    //
    // 사용 예:
    //   const CatalogEntry entries[] = {{id, revision, "Bonjour"}};
    //   auto catalog = CatalogSnapshot::Create("fr", 1, Span<const CatalogEntry>(entries));
    static Result<CatalogSnapshot> Create(StringView culture, uint64 revision,
                                          Span<const CatalogEntry>, CatalogLimits = {}) noexcept;

    // 쿠킹한 이진 catalog(`.textcat` 판 1 — Docs/Design/Localization 7.6절 "LZ5b1a 구현 규칙")를
    // 읽어 snapshot을 만든다. 쓰기는 Localization/CatalogBinary.h의 WriteCatalogBinary다.
    // bytes는 이 호출 동안만 빌린다(번역 묶음은 한 번 복사한다). revision은 파일에 없고 caller가
    // 게시 순서로 준다. 키 묶음(HasCodeKeys)은 검사만 하고 snapshot에 올리지 않는다.
    //
    // 오류: revision=0이나 한도가 MaxCatalogEntries·MaxCatalogBytes를 넘으면 InvalidArgument,
    // 판이 1이 아니면 Unsupported, 항목 수나 culture+번역+키 byte가 한도를 넘으면
    // CapacityExceeded, 그 밖의 형식 위반(표지·길이·해시·순서·범위·UTF-8·정규화되지 않은 culture
    // 등)은 CorruptData, 할당 실패는 OutOfMemory다. 내용은 모두 검사한 뒤 할당하므로 손상 파일은
    // allocator 상태와 상관없이 CorruptData다. 실패는 아무것도 남기지 않는다.
    //
    // 사용 예:
    //   auto catalog = CatalogSnapshot::FromBinary(fileBytes.View(), nextRevision);
    //   if (!catalog) { /* 파일 이름과 catalog.Error()를 기록한다 */ }
    static Result<CatalogSnapshot> FromBinary(Span<const uint8> bytes, uint64 revision,
                                              CatalogLimits = {}) noexcept;
    Result<CatalogSnapshot> Clone() const noexcept;
    void Reset() noexcept;
    bool IsValid() const noexcept;
    // 반환 뷰는 같은 데이터를 보존하는 snapshot이 살아 있는 동안만 유효하다.
    // invalid snapshot은 빈 culture와 revision=0을 반환한다.
    StringView Culture() const noexcept;
    uint64 Revision() const noexcept;
    usize EntryCount() const noexcept;

private:
    explicit CatalogSnapshot(detail::CatalogData* data) noexcept : data_(data) {
    }

    // 빈 데이터(culture·revision만 채움)를 문구 allocator에 만든다(Create·FromBinary가 쓴다).
    static Result<CatalogSnapshot> Allocate(StringView culture, uint64 revision) noexcept;

    detail::CatalogData* data_ = nullptr;
    friend class detail::TextResolver;
    friend struct detail::CatalogAccess;
};

// 현재 snapshot 한 개를 게시한다. Publish/Acquire/Close는 서로 동시 호출할 수 있다.
// 교체 전 snapshot은 기존 reader가 계속 보존하며 store가 소멸한 뒤에도 유효하다.
// 소멸은 모든 store API 호출 종료 뒤 수행한다. allocator 콜백은 store gate 밖에서 실행한다.
// Publish 순서는 caller가 결정한다. culture/revision의 최신성이나 비동기 요청 순서를 추측하지
// 않는다.
class ROCKS_LOCALIZATION_API CatalogStore {
public:
    CatalogStore() noexcept = default;
    ~CatalogStore() noexcept;
    CatalogStore(const CatalogStore&) = delete;
    CatalogStore& operator=(const CatalogStore&) = delete;

    // invalid 입력은 InvalidArgument다. 실패하면 현재 게시값은 유지한다.
    Result<void> Publish(const CatalogSnapshot&) noexcept;
    // 아직 게시하지 않았다면 NotFound, Close 이후에는 ShuttingDown이다.
    Result<CatalogSnapshot> Acquire() const noexcept;
    // 새 Publish/Acquire만 닫는다. 이미 획득한 snapshot을 무효화하지 않는다. 반복 호출 가능하다.
    void Close() noexcept;

private:
    mutable platform::Mutex gate_;
    CatalogSnapshot current_;
    bool closed_ = false;
};

} // namespace rocks
