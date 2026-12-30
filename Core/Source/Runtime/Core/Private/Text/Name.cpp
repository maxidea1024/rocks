#include <Core/Text/NamePool.h>
#include <Core/Hash/TypeHash.h>
#include <Base/Checked.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Platform/Memory.h>

namespace rocks {
namespace {

struct DomainSource {
    platform::Mutex gate;
    uint64 next = 1;
};

Result<uint64> TakeDomain() noexcept {
    // 첫 사용 시 구성하여 다른 translation unit의 전역 초기화 순서에 의존하지 않는다.
    // 발급량은 process 수명 동안만 유효하다. 마지막 값 뒤의 0은 영구 소진 sentinel이다.
    static DomainSource source;
    platform::LockGuard lock(source.gate);
    if (source.next == 0) {
        return Result<uint64>::Failure(ErrorCode::Overflow);
    }

    return Result<uint64>::Success(source.next++);
}

uint8 FoldAscii(uint8 value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<uint8>(value + ('a' - 'A')) : value;
}

struct ParsedName {
    usize baseBytes;
    // 번호가 없으면 0이고, 번호가 있으면 외부 번호 + 1이다.
    uint32 number;
};

ParsedName ParseName(StringView source) noexcept {
    const usize size = source.ByteCount();
    usize firstDigit = size;
    while (firstDigit != 0) {
        const char value = source.Data()[firstDigit - 1];
        if (value < '0' || value > '9') {
            break;
        }
        --firstDigit;
    }

    const usize digits = size - firstDigit;
    if (digits == 0 || digits > 10 || firstDigit == 0 || source.Data()[firstDigit - 1] != '_' ||
        (digits > 1 && source.Data()[firstDigit] == '0')) {
        return {size, 0};
    }

    uint64 value = 0;
    for (usize index = firstDigit; index < size; ++index) {
        value = value * 10 + static_cast<uint64>(source.Data()[index] - '0');
    }
    // UE5.8은 MAX_int32 미만의 외부 번호만 접미사로 해석한다(NameTypes.h ParseNumberFromName).
    if (value >= static_cast<uint64>(NumericLimits<int32>::Max())) {
        return {size, 0};
    }
    return {firstDigit - 1, static_cast<uint32>(value + 1)};
}

bool IsNoneBase(StringView source, usize baseBytes) noexcept {
    return baseBytes == 4 && FoldAscii(static_cast<uint8>(source.Data()[0])) == 'n' &&
           FoldAscii(static_cast<uint8>(source.Data()[1])) == 'o' &&
           FoldAscii(static_cast<uint8>(source.Data()[2])) == 'n' &&
           FoldAscii(static_cast<uint8>(source.Data()[3])) == 'e';
}

// value의 가장 높은 bit의 번호다. 0이면 안 된다.
constexpr uint32 TopBit(uint64 value) noexcept {
    return 63 - platform::PlatformMath::CountLeadingZeros64(value);
}

// 이름의 hash 둘이다. bucket은 아래 bit로 고르므로 섞는다. hashMask는 섞은 뒤에 건다.
struct NameHashes {
    uint64 display = 0; // base와 번호
    uint64 base = 0;
};

NameHashes HashName(StringView source, usize baseBytes, uint32 number) noexcept {
    const uint64 base = HashStringBytesIgnoringAsciiCase(StringView(source.Data(), baseBytes));
    return {.display = HashCombine(base, number), .base = MixHash(base)};
}

// NameKey 영속 알고리즘 v1이다. pool 내부 hash(HashName)와 분리해 두며 값을 바꾸지 않는다.
uint64 NameKeyHashV1(StringView value, usize baseBytes) noexcept {
    uint64 hash = 14695981039346656037ull;
    for (usize index = 0; index < baseBytes; ++index) {
        hash ^= FoldAscii(static_cast<uint8>(value.Data()[index]));
        hash *= 1099511628211ull;
    }
    hash = (hash ^ (hash >> 30)) * 0xbf58476d1ce4e5b9ull;
    hash = (hash ^ (hash >> 27)) * 0x94d049bb133111ebull;
    hash ^= hash >> 31;
    return hash == 0 ? 1 : hash;
}

NameKey KeyFor(StringView source) noexcept {
    const ParsedName parsed = ParseName(source);
    if (parsed.baseBytes == 0) {
        return {};
    }
    if (IsNoneBase(source, parsed.baseBytes)) {
        return NameKey{0, parsed.number};
    }
    return NameKey{NameKeyHashV1(source, parsed.baseBytes), parsed.number};
}

bool EqualBase(StringView left, StringView right, usize baseBytes) noexcept {
    for (usize index = 0; index < baseBytes; ++index) {
        if (FoldAscii(static_cast<uint8>(left.Data()[index])) !=
            FoldAscii(static_cast<uint8>(right.Data()[index]))) {
            return false;
        }
    }
    return true;
}

} // namespace

struct NamePool::Entry {
    // Displays와 Bases에서 다음 것과, 거기서 쓰는 hash다.
    Entry* next[2]{};
    uint64 hash[2]{};
    uint64 id = 0;
    uint64 comparisonId = 0;
    uint32 number = 0;
    usize baseBytes = 0;
    usize bytes = 0;

    char* Data() noexcept {
        return reinterpret_cast<char*>(this + 1);
    }

    StringView View() const noexcept {
        return StringView(reinterpret_cast<const char*>(this + 1), bytes);
    }
};

namespace {

// 칸이 slots개인 조각의 byte다. 칸마다 표 셋의 포인터가 있다.
constexpr usize SegmentBytes(uint64 slots) noexcept {
    return static_cast<usize>(slots) * 3 * sizeof(void*);
}

} // namespace

uint64 NamePool::Slots::MissingAt(uint64 index) const noexcept {
    if (index < InlineCount) {
        return 0;
    }

    const uint32 top = TopBit(index);
    return segments[top - InlineBits] == nullptr ? uint64{1} << top : 0;
}

NamePool::Entry*& NamePool::Slots::At(Table table, uint64 index) noexcept {
    if (index < InlineCount) {
        return first[table][index];
    }

    const uint32 top = TopBit(index);
    const uint64 count = uint64{1} << top;
    return segments[top - InlineBits][table * count + (index - count)];
}

NamePool::Entry* NamePool::Slots::Get(Table table, uint64 index) const noexcept {
    return const_cast<Slots*>(this)->At(table, index);
}

NameLease::NameLease(NamePool& pool, Name name, StringView view) noexcept
    : pool_(&pool), name_(name), view_(view) {
}

NameLease::~NameLease() noexcept {
    Reset();
}

NameLease::NameLease(NameLease&& other) noexcept
    : pool_(other.pool_), name_(other.name_), view_(other.view_) {
    other.pool_ = nullptr;
    other.name_ = {};
    other.view_ = {};
}

NameLease& NameLease::operator=(NameLease&& other) noexcept {
    if (this != &other) {
        Reset();
        pool_ = other.pool_;
        name_ = other.name_;
        view_ = other.view_;
        other.pool_ = nullptr;
        other.name_ = {};
        other.view_ = {};
    }

    return *this;
}

NameLease::operator bool() const noexcept {
    return pool_ != nullptr;
}

Name NameLease::Identifier() const noexcept {
    return name_;
}

StringView NameLease::View() const noexcept {
    return view_;
}

StringView NameLease::BaseView() const noexcept {
    if (!name_.HasNumber()) {
        return view_;
    }

    // Acquire가 표시 entry와 번호를 함께 검증한다. lease 수명은 원문 저장소를 보호한다.
    return StringView(view_.Data(), ParseName(view_).baseBytes);
}

NameKey NameLease::Key() const noexcept {
    return pool_ == nullptr ? NameKey{} : KeyFor(view_);
}

Result<NameLease> NameLease::TryClone() const noexcept {
    if (pool_ == nullptr) {
        return Result<NameLease>::Failure(ErrorCode::StaleHandle);
    }

    return pool_->Acquire(name_);
}

void NameLease::Reset() noexcept {
    NamePool* pool = pool_;
    pool_ = nullptr;
    name_ = {};
    view_ = {};
    if (pool != nullptr) {
        pool->ReleaseLease();
    }
}

NamePool::NamePool(Allocator& allocator) noexcept : allocator_(&allocator) {
}

NamePool::~NamePool() noexcept {
    if (!Shutdown()) {
        platform::Fatal("NamePool destroyed with active operations or leases");
    }
}

Result<void> NamePool::Initialize(NamePoolConfig config) noexcept {
    {
        platform::LockGuard lock(gate_);
        if (state_ == State::Running) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        if (state_ != State::Stopped) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        state_ = State::Initializing;
        ++stats_.activeOperations;
    }

    // 전역 domain gate와 pool gate를 동시에 보유하지 않는다.
    auto domain = TakeDomain();
    platform::LockGuard lock(gate_);
    --stats_.activeOperations;
    if (state_ != State::Initializing) {
        // domain 발급 중 Shutdown이 admission을 닫았다면 다시 열지 않는다.
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (!domain) {
        state_ = State::Stopped;
        return Result<void>::Failure(domain.Error());
    }

    config_ = config;
    stats_ = {};
    stats_.domain = domain.Value();
    stats_.accepting = true;
    state_ = State::Running;
    return Result<void>::Success();
}

Result<Name> NamePool::TryIntern(StringView source) noexcept {
    // 검사·분해·hash는 pool 상태를 읽지 않으므로 gate 밖에서 한다. 오류는 실행 상태부터 본다.
    usize allocationBytes = 0;
    const bool fits = TryAdd(sizeof(Entry), source.ByteCount(), allocationBytes) &&
                      TryAdd(allocationBytes, 1, allocationBytes);
    const auto valid = source.ValidateUtf8();
    const ParsedName parsed = ParseName(source);
    const bool noneBase = IsNoneBase(source, parsed.baseBytes);
    const bool canonicalNone = source.IsEmpty() || (parsed.number != 0 && parsed.baseBytes == 0) ||
                               (source == StringView("None"));
    NameHashes hashes = HashName(source, parsed.baseBytes, parsed.number);
    uint64 missing = 0;
    {
        platform::LockGuard lock(gate_);
        if (state_ != State::Running) {
            return Result<Name>::Failure(ErrorCode::ShuttingDown);
        }

        if (!fits) {
            return Result<Name>::Failure(ErrorCode::Overflow);
        }

        if (!valid) {
            return Result<Name>::Failure(valid.Error());
        }

        // 기본 None은 별도 entry가 필요 없고 닫힌 pool에서 새 이름을 발급하지 않는다.
        if (canonicalNone) {
            return Result<Name>::Success(Name{});
        }

        hashes.display &= config_.hashMask;
        hashes.base &= config_.hashMask;
        if (const Entry* found = FindBytes(source, hashes.display)) {
            return Result<Name>::Success(TokenFor(*found));
        }

        if (stats_.activeOperations == NumericLimits<uint64>::Max() ||
            stats_.entryCount >= Slots::MaxCount) {
            return Result<Name>::Failure(ErrorCode::Overflow);
        }

        const uint64 remainingEntries = config_.maxEntries - stats_.entryCount;
        const usize remainingBytes = config_.maxStorageBytes - stats_.storageBytes;
        if (stats_.pendingEntries >= remainingEntries ||
            allocationBytes > remainingBytes - stats_.pendingStorageBytes) {
            return Result<Name>::Failure(ErrorCode::CapacityExceeded);
        }

        ++stats_.activeOperations;
        ++stats_.pendingEntries;
        stats_.pendingStorageBytes += allocationBytes;
        missing = slots_.MissingAt(stats_.entryCount);
    }

    auto allocation = allocator_->Allocate(allocationBytes, alignof(Entry));
    if (!allocation) {
        FinishOperation(allocationBytes);
        return Result<Name>::Failure(allocation.Error());
    }

    if (allocation.Value() == nullptr) {
        platform::Fatal("Allocator returned null for a nonzero name allocation");
    }

    Entry* candidate = InitializeAt<Entry>(allocation.Value());
    candidate->hash[Displays] = hashes.display;
    candidate->hash[Bases] = hashes.base;
    candidate->number = parsed.number;
    candidate->baseBytes = parsed.baseBytes;
    candidate->bytes = source.ByteCount();
    platform::MemoryCopy(candidate->Data(), source.Data(), source.ByteCount());
    candidate->Data()[candidate->bytes] = '\0';

    Name result{};
    ErrorCode error = ErrorCode::None;
    Entry** segment = nullptr;
    uint64 segmentSlots = 0;
    for (;;) {
        // 할당하는 동안 다른 호출이 이름을 게시했을 수 있다. 그래서 필요한 조각은 gate를 다시 쥘
        // 때마다 새로 본다. 남이 할당하는 조각을 기다리지 않는다.
        if (missing != segmentSlots) {
            FreeSegment(segment);
            segment = nullptr;
            segmentSlots = missing;
            if (missing != 0) {
                auto made = TryMakeSegment(missing);
                if (!made) {
                    error = made.Error();
                    break;
                }

                segment = made.Value();
            }
        }

        platform::LockGuard lock(gate_);
        if (state_ != State::Running) {
            error = ErrorCode::ShuttingDown;
            break;
        }

        if (const Entry* found = FindBytes(source, hashes.display)) {
            result = TokenFor(*found);
            break;
        }

        const uint64 index = stats_.entryCount;
        if (index >= Slots::MaxCount) {
            error = ErrorCode::Overflow;
            break;
        }

        missing = slots_.MissingAt(index);
        if (missing != 0) {
            if (missing != segmentSlots) {
                continue;
            }

            slots_.segments[TopBit(index) - Slots::InlineBits] = segment;
            stats_.indexBytes += SegmentBytes(segmentSlots);
            segment = nullptr;
        }

        candidate->id = index + 1;
        const Entry* first = noneBase ? nullptr : FindBase(source, parsed.baseBytes, hashes.base);
        candidate->comparisonId =
            noneBase ? 0 : (first != nullptr ? first->comparisonId : candidate->id);
        Publish(*candidate);
        stats_.storageBytes += allocationBytes;
        --stats_.pendingEntries;
        stats_.pendingStorageBytes -= allocationBytes;
        result = TokenFor(*candidate);
        if (segment == nullptr) {
            --stats_.activeOperations;
            return Result<Name>::Success(result);
        }

        candidate = nullptr;
        break;
    }

    // 쓰지 않은 후보와 조각을 gate 밖에서 해제한다. allocator callback이 진행되는 동안도
    // operation과 예산 예약을 유지하여 Shutdown 성공이 미완료 cleanup을 앞지르지 못하게 한다.
    FreeSegment(segment);
    usize reserved = 0;
    if (candidate != nullptr) {
        FreeEntry(candidate);
        reserved = allocationBytes;
    }

    FinishOperation(reserved);
    return error != ErrorCode::None ? Result<Name>::Failure(error) : Result<Name>::Success(result);
}

Result<Name> NamePool::TryFind(StringView source) const noexcept {
    // 검사·분해·hash는 pool 상태를 읽지 않으므로 gate 밖에서 한다. 오류 순서는 TryIntern과 같게
    // 실행 상태를 먼저 본다.
    const auto valid = source.ValidateUtf8();
    const ParsedName parsed = ParseName(source);
    const bool noneBase = IsNoneBase(source, parsed.baseBytes);
    const NameHashes hashes = HashName(source, parsed.baseBytes, parsed.number);
    platform::LockGuard lock(gate_);
    if (state_ != State::Running) {
        return Result<Name>::Failure(ErrorCode::ShuttingDown);
    }

    if (!valid) {
        return Result<Name>::Failure(valid.Error());
    }

    // 빈 base(빈 문자열과 "_7")는 기본 None이다. 정확히 "None"인 원문은 TryIntern이 entry를 만들지
    // 않으므로 아래 None 변형 분기에서 기본 None이 된다.
    if (parsed.baseBytes == 0) {
        return Result<Name>::Success(Name{});
    }

    bool exact = false;
    const Entry* display = FindDisplay(source, parsed.baseBytes, parsed.number,
                                       hashes.display & config_.hashMask, exact);
    // 번호 없는 None의 첫 표시는 정적 "None"이다(기본 None은 entry 없이 언제나 있다).
    if (noneBase && parsed.number == 0 && !exact) {
        return Result<Name>::Success(Name{});
    }

    if (display != nullptr) {
        return Result<Name>::Success(TokenFor(*display));
    }

    return Result<Name>::Failure(ErrorCode::NotFound);
}

Result<Name> NamePool::TryFindIdentity(uint64 id, uint32 number) const noexcept {
    platform::LockGuard lock(gate_);
    if (state_ != State::Running) {
        return Result<Name>::Failure(ErrorCode::ShuttingDown);
    }

    if (id == 0 && number == 0) {
        return Result<Name>::Success(Name{});
    }

    // 비교 identity는 같은 base의 첫 entry의 id이므로 거기서 base를 얻는다. 표시로만 쓰인 id면 비교
    // identity가 id인 entry가 없어 아래에서 찾지 못한다.
    StringView base("None");
    if (id != 0) {
        const Entry* first = id <= stats_.entryCount ? slots_.Get(ById, id - 1) : nullptr;
        if (first == nullptr) {
            return Result<Name>::Failure(ErrorCode::NotFound);
        }

        base = StringView(first->View().Data(), first->baseBytes);
    }

    const uint64 hash = HashName(base, base.ByteCount(), number).display & config_.hashMask;
    const Entry* found = nullptr;
    for (const Entry* entry = slots_.Get(Displays, BucketOf(hash, BucketCount(stats_.entryCount)));
         entry != nullptr; entry = entry->next[Displays]) {
        if (entry->comparisonId == id && entry->number == number &&
            (found == nullptr || entry->id < found->id)) {
            found = entry;
        }
    }

    return found != nullptr ? Result<Name>::Success(TokenFor(*found))
                            : Result<Name>::Failure(ErrorCode::NotFound);
}

// gate를 쥔 상태에서 부른다(domain을 읽는다).
Name NamePool::TokenFor(const Entry& entry) const noexcept {
    return Name{stats_.domain, entry.comparisonId, entry.id, entry.number,
                entry.comparisonId == 0 ? NameKind::NoneDisplay : NameKind::Normal};
}

uint64 NamePool::BucketCount(uint64 entries) noexcept {
    return entries > Slots::InlineCount ? entries : Slots::InlineCount;
}

// 앞의 bucket부터 하나씩 둘로 나눈 상태다(linear hashing). 아직 나누지 않은 것의 짝은 나누기 전의
// 것에 있다.
uint64 NamePool::BucketOf(uint64 hash, uint64 buckets) noexcept {
    const uint64 half = uint64{1} << TopBit(buckets);
    const uint64 bucket = hash & (half * 2 - 1);
    return bucket < buckets ? bucket : bucket - half;
}

void NamePool::Link(Table table, Entry& entry) noexcept {
    Entry*& head = slots_.At(table, BucketOf(entry.hash[table], BucketCount(stats_.entryCount)));
    entry.next[table] = head;
    head = &entry;
}

// entryCount를 하나 늘려 생긴 마지막 bucket으로 짝의 것을 나눈다.
void NamePool::Split(Table table) noexcept {
    const uint64 buckets = stats_.entryCount;
    const uint64 added = buckets - 1;
    const uint64 half = uint64{1} << TopBit(added);
    Entry*& source = slots_.At(table, added - half);
    Entry* rest = source;
    source = nullptr;
    while (rest != nullptr) {
        Entry* next = rest->next[table];
        Link(table, *rest);
        rest = next;
    }
}

// id와 비교 identity를 정한 entry를 표에 넣는다. 그 순번의 칸이 있어야 한다.
void NamePool::Publish(Entry& entry) noexcept {
    slots_.At(ById, stats_.entryCount) = &entry;
    ++stats_.entryCount;
    if (stats_.entryCount > Slots::InlineCount) {
        Split(Displays);
        Split(Bases);
    }

    Link(Displays, entry);
    if (entry.comparisonId == entry.id) {
        Link(Bases, entry);
    }
}

NamePool::Entry* NamePool::FindBytes(StringView source, uint64 hash) const noexcept {
    for (Entry* entry = slots_.Get(Displays, BucketOf(hash, BucketCount(stats_.entryCount)));
         entry != nullptr; entry = entry->next[Displays]) {
        if (entry->hash[Displays] == hash && entry->View() == source) {
            return entry;
        }
    }

    return nullptr;
}

NamePool::Entry* NamePool::FindBase(StringView source, usize baseBytes,
                                    uint64 hash) const noexcept {
    for (Entry* entry = slots_.Get(Bases, BucketOf(hash, BucketCount(stats_.entryCount)));
         entry != nullptr; entry = entry->next[Bases]) {
        if (entry->hash[Bases] == hash && entry->baseBytes == baseBytes &&
            EqualBase(entry->View(), source, baseBytes)) {
            return entry;
        }
    }

    return nullptr;
}

// byte가 같은 표시 entry가 있으면 그것을 돌려주고 exact를 true로 둔다. 없으면 비교 identity(base)와
// 번호가 같은 표시 가운데 가장 먼저 게시된 entry다(없으면 null). byte가 같은 entry는 분해 결과도
// 같으므로 후보 조건 안에 있다. id가 게시 순번이므로 가장 작은 id가 첫 표시다. 줄의 순서에는 뜻이
// 없다.
NamePool::Entry* NamePool::FindDisplay(StringView source, usize baseBytes, uint32 number,
                                       uint64 hash, bool& exact) const noexcept {
    exact = false;
    Entry* first = nullptr;
    for (Entry* entry = slots_.Get(Displays, BucketOf(hash, BucketCount(stats_.entryCount)));
         entry != nullptr; entry = entry->next[Displays]) {
        if (entry->hash[Displays] != hash || entry->number != number ||
            entry->baseBytes != baseBytes || !EqualBase(entry->View(), source, baseBytes)) {
            continue;
        }

        if (entry->View() == source) {
            exact = true;
            return entry;
        }

        if (first == nullptr || entry->id < first->id) {
            first = entry;
        }
    }

    return first;
}

uint64 NamePool::LongestChain(Table table) const noexcept {
    platform::LockGuard lock(gate_);
    uint64 longest = 0;
    for (uint64 bucket = 0; bucket < BucketCount(stats_.entryCount); ++bucket) {
        uint64 length = 0;
        for (const Entry* entry = slots_.Get(table, bucket); entry != nullptr;
             entry = entry->next[table]) {
            ++length;
        }

        longest = length > longest ? length : longest;
    }

    return longest;
}

Result<NamePool::Entry**> NamePool::TryMakeSegment(uint64 count) noexcept {
    static_assert(TableCount == 3);
    auto memory = allocator_->Allocate(SegmentBytes(count), alignof(Entry*));
    if (!memory) {
        return Result<Entry**>::Failure(memory.Error());
    }

    if (memory.Value() == nullptr) {
        platform::Fatal("Allocator returned null for a nonzero name table allocation");
    }

    auto** segment = static_cast<Entry**>(memory.Value());
    for (uint64 index = 0; index < count * TableCount; ++index) {
        InitializeAt<Entry*>(segment + index, nullptr);
    }

    return Result<Entry**>::Success(segment);
}

void NamePool::FreeSegment(Entry** segment) noexcept {
    if (segment != nullptr && !allocator_->Deallocate(segment)) {
        platform::Fatal("Name table storage was not owned by its allocator");
    }
}

Result<NameLease> NamePool::Acquire(Name name) noexcept {
    platform::LockGuard lock(gate_);
    if (state_ != State::Running) {
        return Result<NameLease>::Failure(ErrorCode::ShuttingDown);
    }

    if (!name.IsValid()) {
        return Result<NameLease>::Failure(ErrorCode::StaleHandle);
    }
    // 기본 None은 pool 저장소를 사용하지 않지만 lease 수명·shutdown 규약은 동일하다.
    if (name.kind == NameKind::None) {
        if (stats_.activeLeases == NumericLimits<uint64>::Max()) {
            return Result<NameLease>::Failure(ErrorCode::Overflow);
        }
        ++stats_.activeLeases;
        return Result<NameLease>::Success(NameLease(*this, name, StringView("None")));
    }
    if (name.domain != stats_.domain) {
        return Result<NameLease>::Failure(ErrorCode::StaleHandle);
    }

    // id는 1부터의 게시 순번이다. 만들어 낸 token일 수 있으므로 범위부터 본다.
    Entry* entry = name.displayId != 0 && name.displayId <= stats_.entryCount
                       ? slots_.Get(ById, name.displayId - 1)
                       : nullptr;
    if (entry != nullptr && entry->comparisonId == name.id && entry->number == name.number) {
        if (stats_.activeLeases == NumericLimits<uint64>::Max()) {
            return Result<NameLease>::Failure(ErrorCode::Overflow);
        }

        ++stats_.activeLeases;
        return Result<NameLease>::Success(NameLease(*this, name, entry->View()));
    }

    return Result<NameLease>::Failure(ErrorCode::StaleHandle);
}

void NamePool::ReleaseLease() noexcept {
    platform::LockGuard lock(gate_);
    if (stats_.activeLeases == 0) {
        platform::Fatal("NameLease count underflow");
    }

    --stats_.activeLeases;
}

void NamePool::FinishOperation(usize reservedBytes) noexcept {
    platform::LockGuard lock(gate_);
    if (stats_.activeOperations == 0 ||
        (reservedBytes != 0 &&
         (stats_.pendingEntries == 0 || stats_.pendingStorageBytes < reservedBytes))) {
        platform::Fatal("NamePool operation reservation underflow");
    }

    if (reservedBytes != 0) {
        --stats_.pendingEntries;
        stats_.pendingStorageBytes -= reservedBytes;
    }

    --stats_.activeOperations;
}

void NamePool::FreeEntry(Entry* entry) noexcept {
    static_assert(IsTriviallyDestructibleV<RemovePointerT<decltype(entry)>>);
    if (!allocator_->Deallocate(entry)) {
        platform::Fatal("Name entry storage was not owned by its allocator");
    }
}

Result<void> NamePool::Shutdown() noexcept {
    Slots detached;
    uint64 count = 0;
    {
        platform::LockGuard lock(gate_);
        if (state_ == State::Stopped) {
            return Result<void>::Success();
        }

        if (state_ == State::Reclaiming) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        state_ = State::Closing;
        stats_.accepting = false;
        if (stats_.activeOperations != 0 || stats_.activeLeases != 0) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        detached = slots_;
        slots_ = {};
        count = stats_.entryCount;
        state_ = State::Reclaiming;
        stats_.reclaiming = true;
    }

    for (uint64 index = 0; index < count; ++index) {
        FreeEntry(detached.Get(ById, index));
    }

    for (Entry** segment : detached.segments) {
        FreeSegment(segment);
    }

    platform::LockGuard lock(gate_);
    stats_.entryCount = 0;
    stats_.storageBytes = 0;
    stats_.indexBytes = 0;
    stats_.reclaiming = false;
    state_ = State::Stopped;
    return Result<void>::Success();
}

NamePoolStats NamePool::Stats() const noexcept {
    platform::LockGuard lock(gate_);
    return stats_;
}

Result<NameKey> TryMakeNameKey(StringView text) noexcept {
    auto valid = text.ValidateUtf8();
    if (!valid) {
        return Result<NameKey>::Failure(valid.Error());
    }
    return Result<NameKey>::Success(KeyFor(text));
}

NameTextParts SplitNameText(StringView text) noexcept {
    const ParsedName parsed = ParseName(text);
    return NameTextParts{StringView(text.Data(), parsed.baseBytes), parsed.number};
}

bool NameTextEquals(StringView left, StringView right) noexcept {
    const ParsedName leftParsed = ParseName(left);
    const ParsedName rightParsed = ParseName(right);
    // 빈 base는 번호와 무관하게 기본 None이고, base "None"(ASCII 대소문자 무시)은 번호로만 구별한다
    // (TryIntern의 None 판정·KeyFor와 같다).
    const bool leftNone = leftParsed.baseBytes == 0 || IsNoneBase(left, leftParsed.baseBytes);
    const bool rightNone = rightParsed.baseBytes == 0 || IsNoneBase(right, rightParsed.baseBytes);
    if (leftNone || rightNone) {
        const uint32 leftNumber = leftParsed.baseBytes == 0 ? 0 : leftParsed.number;
        const uint32 rightNumber = rightParsed.baseBytes == 0 ? 0 : rightParsed.number;
        return leftNone && rightNone && leftNumber == rightNumber;
    }

    return leftParsed.number == rightParsed.number &&
           leftParsed.baseBytes == rightParsed.baseBytes &&
           EqualBase(left, right, leftParsed.baseBytes);
}

} // namespace rocks
