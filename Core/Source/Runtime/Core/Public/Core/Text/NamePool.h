#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Platform/Sync.h>

namespace rocks {

namespace detail {
struct NamePoolTestAccess;
} // namespace detail

struct NamePoolConfig {
    uint64 maxEntries = 65536;
    // entry metadata와 마지막 NUL을 포함한 요청 storage byte 예산이다. allocator 자체 비용 제외.
    // 게시된 entry와 아직 게시되지 않은 후보 예약의 합에 적용하여 경합 시 임시 할당도 제한한다.
    usize maxStorageBytes = 16 * 1024 * 1024;
    // 충돌 회귀를 위한 축소 mask다. 0이면 모든 이름이 같은 hash이며 비교 규칙으로 구분한다.
    // 기본값은 모든 bit(축소 없음)다. 기본값을 성능/보안 보장으로 해석하지 않는다. hash와 id는
    // 공개 저장 형식이 아니다.
    uint64 hashMask = NumericLimits<uint64>::Max();

    // 모든 필드가 같은지다(필드가 늘어도 빠지지 않게 기본 비교).
    bool operator==(const NamePoolConfig&) const noexcept = default;
};

// gate에서 복사한 bookkeeping snapshot이다. pending은 실제 할당 전 예약도 포함한다.
// reclaiming 중 게시 count/byte는 detach한 전체 묶음 값이며 회수 완료 시 함께 0이 된다.
// 한 snapshot만으로 다른 caller의 종료나 allocator 전체 메모리 상태를 증명하지 않는다.
struct NamePoolStats {
    uint64 domain = 0;
    uint64 entryCount = 0;
    usize storageBytes = 0;
    uint64 pendingEntries = 0;
    usize pendingStorageBytes = 0;
    uint64 activeOperations = 0;
    uint64 activeLeases = 0;
    // 이름이 64개를 넘을 때 더한 찾기 표의 byte다. maxStorageBytes에 들지 않는다. 회수를 마치면
    // 0이다.
    usize indexBytes = 0;
    bool accepting = false;
    bool reclaiming = false;
};

// 유효 UTF-8 원문을 immutable entry로 intern한다. ASCII 문자만 대소문자를 구분하지 않고
// 비교하며 비ASCII는 byte 단위로 비교한다. Unicode folding·정규화는 제공하지 않는다.
// 동일 비교 이름의 서로 다른 원문은 별도 표시 entry를 사용하므로 예산을 추가로 소비한다.
// 숫자 접미사 `_N`은 UE5.8 규칙으로 분리한다. 빈 base의 유효 번호는 기본 None이다.
// 빈 문자열과 "None"은 기본 None과 같고, None의 표시 변형도 필요한 경우 entry를 사용한다.
// 찾는 시간은 이름 수에 달려 있지 않다. 표시 hash는 (대소문자를 접은 base, 번호)이고, bucket은
// 이름을 게시할 때마다 하나씩 는다. 표의 할당은 64개를 넘은 뒤 이름 수가 2의 거듭제곱을 넘을 때만
// 있다. 대소문자 표기만 다른 이름과 hash가 충돌한 이름은 한 줄에 서며, 원문과 ASCII 대소문자 비교로
// 가른다. gate는 하나다. pool은 allocator를 빌린다. 병행 사용에는 thread-safe allocator가 필요하다.
// allocator의 호출과 후보/entry 해제는 gate 밖에서 한다. 콜백은 Stats/Shutdown에 재진입 가능하지만
// pool 파괴는 금지다.
class ROCKS_CORE_API NamePool {
public:
    explicit NamePool(Allocator& allocator) noexcept;
    ~NamePool() noexcept;
    NamePool(const NamePool&) = delete;
    NamePool& operator=(const NamePool&) = delete;
    NamePool(NamePool&&) = delete;
    NamePool& operator=(NamePool&&) = delete;

    // 중지된 pool만 초기화한다. 새 process-local domain으로 이전 token을 구별한다.
    // domain 소진은 Overflow이며 wrap/reuse하지 않는다. 생성/초기화는 entry storage를 할당하지
    // 않는다.
    Result<void> Initialize(NamePoolConfig config = {}) noexcept;

    // 호출 중 source storage가 유효하고 변하지 않아야 한다. 빈 문자열과 embedded NUL도 유효하다.
    // 후보 할당 전후 중복을 검사한다. OOM/한도/종료 실패 시 게시된 entry는 변하지 않는다.
    // 다른 후보의 예약 때문에 잠시 CapacityExceeded일 수 있다. 동일 원문은 같은 표시 entry를
    // 재사용하고, ASCII 대소문자만 다른 원문은 같은 비교 identity와 별도 표시 entry를 갖는다.
    Result<Name> TryIntern(StringView source) noexcept;

    // source를 intern하지 않고 이미 게시된 이름에서 찾는다(UE FNAME_Find 대응). entry·예산
    // 예약·할당을 만들지 않으므로, 사용자 입력이나 Map<Name> 키 조회처럼 런타임 문자열이 pool을
    // 늘리면 안 되는 자리에 쓴다.
    //
    // 결과는 같은 source를 TryIntern한 결과와 ==이다(비교 identity와 번호가 같다). 표시 entry는
    // 다음 순서로 고른다:
    // - 기본 None(빈 문자열, "None", 빈 base의 번호 이름 "_7")은 언제나 찾으며 기본 None 토큰이다.
    // - source와 byte가 같은 표시 entry가 있으면 그 토큰이다(TryIntern 결과와 필드까지 같다).
    // - 없으면 비교 identity와 번호가 같은 표시 가운데 가장 먼저 게시된 entry의 토큰이다.
    //   "Actor_7"만 있을 때 "ACTOR_7"을 찾으면 표시가 "Actor_7"인 토큰이다.
    // - 번호 없는 None 표시 변형("none")은 기본 None 토큰이다.
    // - 같은 base라도 번호가 같은 entry가 없으면 없음이다("Actor"만 있으면 "Actor_7"은 없음).
    //   표시 entry가 번호까지 담으므로 그런 토큰은 Acquire로 읽을 수 없다.
    //
    // 반환: 없으면 NotFound, 잘못된 UTF-8은 InvalidArgument, 실행 중이 아니면(Initialize 전,
    // Shutdown 시작 뒤) ShuttingDown이다(TryIntern과 같은 순서). 어떤 결과도 pool을 바꾸지 않는다.
    //
    // 동시성: gate 안에서 조회만 하고 allocator를 부르지 않는다. TryIntern·Acquire·Shutdown과
    // 병행해도 되며, 아직 게시되지 않은 병행 TryIntern의 이름은 NotFound일 수 있다. 호출 중
    // source storage가 유효하고 변하지 않아야 한다.
    //
    // 수명: 결과는 값 토큰이다. 원문은 Acquire로 lease를 얻어 읽는다.
    //
    // 사용 예:
    //   auto found = names.TryFind(input);
    //   if (!found) {
    //       // NotFound면 그런 이름의 Map 키도 없다(새 이름을 만들지 않는다)
    //   }
    Result<Name> TryFind(StringView source) const noexcept;

    // 비교 identity만 남긴 이름을 되찾는다. id와 number는 이 pool이 발급한 Name의 id와 number다. 두
    // 이름이 ==인지만 필요해서 나머지를 버린 자리(애니메이션 그래프의 값 칸)에서 원문이 다시 필요할
    // 때 쓴다. 결과는 그 이름과 ==이고, 표시는 TryFind처럼 번호가 같은 것 가운데 처음 게시된
    // 것이다.
    //
    // 오류: 그런 이름이 없으면 NotFound, 실행 중이 아니면 ShuttingDown이다. 다른 pool의 id인지는 알
    // 수 없으므로 부르는 쪽이 지킨다. 동시성과 수명은 TryFind와 같다.
    //
    // 사용 예:
    //   auto name = names.TryFindIdentity(kept.id, kept.number);   // name.Value() == kept
    Result<Name> TryFindIdentity(uint64 id, uint32 number) const noexcept;

    // 기본 None은 실행 중인 임의 pool에서 조회하며 정적 "None" 문자열 lease를 제공한다.
    // 표시를 보존하는 None을 포함한 발급 entry는 현재 domain과 게시 id를 함께 검사한다.
    // foreign/이전 token은 StaleHandle이다.
    // gate에서 lease를 먼저 확보하므로 성공 후 Shutdown은 lease 반환까지 Busy다.
    Result<NameLease> Acquire(Name name) noexcept;

    // admission을 먼저 닫는다. operation cleanup 또는 lease가 남으면 Busy이며 닫힌 상태를 유지한다.
    // lease 반환/호출 종료 후 다시 호출한다. 성공은 모든 entry 해제 완료를 뜻한다.
    // 소멸 전 모든 caller를 join해야 하며, 소멸 시 Busy는 수명 계약 위반으로 Fatal 처리한다.
    Result<void> Shutdown() noexcept;
    NamePoolStats Stats() const noexcept;

private:
    friend class NameLease;
    friend struct detail::NamePoolTestAccess;
    struct Entry;

    enum Table : uint32 {
        Displays, // bucket마다 표시 entry의 줄
        Bases,    // bucket마다 base의 첫 entry의 줄. None은 들지 않는다
        ById,     // 게시 순번(1부터)마다 entry
        TableCount
    };

    // 순번마다 칸 하나를 갖는 표 셋이다. 앞의 64칸은 안에 있고, 그 뒤는 64, 128, 256, …칸짜리
    // 조각을 달아 늘린다. 단 조각은 옮기지 않는다.
    struct Slots {
        static constexpr uint32 InlineBits = 6;
        static constexpr uint64 InlineCount = uint64{1} << InlineBits;
        static constexpr uint32 SegmentCount = 34;
        static constexpr uint64 MaxCount = InlineCount << SegmentCount;

        // index를 담는 조각의 칸 수다. 안에 있거나 이미 달았으면 0이다.
        uint64 MissingAt(uint64 index) const noexcept;
        Entry*& At(Table table, uint64 index) noexcept;
        Entry* Get(Table table, uint64 index) const noexcept;

        Entry* first[TableCount][InlineCount]{};
        Entry** segments[SegmentCount]{};
    };

    enum class State {
        Stopped,
        Initializing,
        Running,
        Closing,
        Reclaiming
    };

    Name TokenFor(const Entry& entry) const noexcept;
    // 게시한 이름 수에 맞는 bucket의 수와, 그 가운데 hash의 bucket이다.
    static uint64 BucketCount(uint64 entries) noexcept;
    static uint64 BucketOf(uint64 hash, uint64 buckets) noexcept;
    void Link(Table table, Entry& entry) noexcept;
    void Split(Table table) noexcept;
    void Publish(Entry& entry) noexcept;
    Entry* FindBytes(StringView source, uint64 hash) const noexcept;
    Entry* FindBase(StringView source, usize baseBytes, uint64 hash) const noexcept;
    Entry* FindDisplay(StringView source, usize baseBytes, uint32 number, uint64 hash,
                       bool& exact) const noexcept;
    // 가장 긴 줄의 길이다. 시험이 본다.
    uint64 LongestChain(Table table) const noexcept;
    Result<Entry**> TryMakeSegment(uint64 count) noexcept;
    void FreeSegment(Entry** segment) noexcept;
    void FinishOperation(usize reservedBytes) noexcept;
    void ReleaseLease() noexcept;
    void FreeEntry(Entry* entry) noexcept;

    Allocator* allocator_;
    mutable platform::Mutex gate_;
    Slots slots_;
    NamePoolConfig config_{};
    NamePoolStats stats_{};
    State state_ = State::Stopped;
};

} // namespace rocks
