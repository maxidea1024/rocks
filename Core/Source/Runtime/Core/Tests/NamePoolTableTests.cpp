#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// 이름이 늘어도 찾는 길이가 늘지 않는 표의 시험이다(Docs/Design/GameNetworking 7.34절 "이름 표").
namespace rocks::detail {

struct NamePoolTestAccess {
    static uint64 LongestDisplayChain(const NamePool& pool) noexcept {
        return pool.LongestChain(NamePool::Displays);
    }

    static uint64 LongestBaseChain(const NamePool& pool) noexcept {
        return pool.LongestChain(NamePool::Bases);
    }
};

} // namespace rocks::detail

namespace rocks::name_pool_table_tests_file {
namespace {

constexpr usize SlotBytes = 3 * sizeof(void*);
constexpr uint64 InlineNames = 64;
constexpr usize MaxText = 48;

struct Text {
    char bytes[MaxText]{};
    usize size = 0;

    StringView View() const noexcept {
        return StringView(bytes, size);
    }
};

template <typename... Args>
Text Write(const char* format, Args... args) noexcept {
    Text text;
    const int size = snprintf(text.bytes, sizeof(text.bytes), format, args...);
    CHECK((size >= 0 && size < static_cast<int>(sizeof(text.bytes))));
    text.size = static_cast<usize>(size);
    return text;
}

bool IsSameToken(const Name& left, const Name& right) noexcept {
    return left.domain == right.domain && left.id == right.id &&
           left.displayId == right.displayId && left.number == right.number &&
           left.kind == right.kind;
}

bool Reads(NamePool& pool, const Name& name, StringView text) noexcept {
    const auto lease = pool.Acquire(name);
    return lease && lease.Value().View() == text;
}

// 처음 넣는 값인지다.
bool Adds(HashSet<uint64>& set, uint64 value) noexcept {
    const auto added = set.Add(value);
    return added && added.Value() == InsertOutcome::Inserted;
}

// 게시한 차례대로 적고 처음부터 훑는 기준 답이다.
struct PlainList {
    struct Row {
        Text text;
        uint64 comparison = 0;
        uint32 number = 0;
    };

    explicit PlainList(Allocator& allocator) noexcept : rows(allocator) {
    }

    Name TokenOf(usize at) const noexcept {
        const Row& row = rows[at];
        return Name{domain, row.comparison, at + 1, row.number,
                    row.comparison == 0 ? NameKind::NoneDisplay : NameKind::Normal};
    }

    static bool IsPlainNone(StringView text) noexcept {
        return SplitNameText(text).base.IsEmpty() || text == StringView("None");
    }

    static bool HasNoneBase(StringView text) noexcept {
        return NameTextEquals(SplitNameText(text).base, StringView("None"));
    }

    Name Intern(StringView text) noexcept {
        if (IsPlainNone(text)) {
            return Name{};
        }

        for (usize at = 0; at < rows.Size(); ++at) {
            if (rows[at].text.View() == text) {
                return TokenOf(at);
            }
        }

        Row row;
        row.text = Write("%.*s", static_cast<int>(text.ByteCount()), text.Data());
        row.number = SplitNameText(text).number;
        row.comparison = HasNoneBase(text) ? 0 : rows.Size() + 1;
        for (usize at = rows.Size(); row.comparison != 0 && at-- > 0;) {
            if (NameTextEquals(SplitNameText(rows[at].text.View()).base,
                               SplitNameText(text).base)) {
                row.comparison = rows[at].comparison;
                break;
            }
        }

        CHECK(rows.TryPushBack(row));
        return TokenOf(rows.Size() - 1);
    }

    // 없으면 거짓이다.
    bool Find(StringView text, Name& found) const noexcept {
        found = Name{};
        if (IsPlainNone(text)) {
            return true;
        }

        for (usize at = 0; at < rows.Size(); ++at) {
            if (rows[at].text.View() == text) {
                found = TokenOf(at);
                return true;
            }
        }

        if (HasNoneBase(text) && SplitNameText(text).number == 0) {
            return true;
        }

        for (usize at = 0; at < rows.Size(); ++at) {
            if (NameTextEquals(rows[at].text.View(), text)) {
                found = TokenOf(at);
                return true;
            }
        }

        return false;
    }

    bool FindIdentity(uint64 id, uint32 number, Name& found) const noexcept {
        found = Name{};
        if (id == 0 && number == 0) {
            return true;
        }

        for (usize at = 0; at < rows.Size(); ++at) {
            if (rows[at].comparison == id && rows[at].number == number) {
                found = TokenOf(at);
                return true;
            }
        }

        return false;
    }

    Array<Row> rows;
    uint64 domain = 0;
};

Text RandomText(RandomStream& random) noexcept {
    static constexpr const char* Bases[] = {"Actor", "aCTOR",  "None", "nOnE", "Wheel", "WHEEL",
                                            "door",  "Door_x", "",     "a",    "B_7",   "Mesh"};
    const char* base = Bases[random.NextUInt32Below(12)];
    switch (random.NextUInt32Below(5)) {
    case 0:
        return Write("%s", base);
    case 1:
        return Write("%s_0%u", base, random.NextUInt32Below(9)); // 번호가 아니다
    case 2:
        return Write("%s%u", base, random.NextUInt32Below(60));
    default:
        return Write("%s_%u", base, random.NextUInt32Below(60));
    }
}

void AgreesWithAPlainList(uint64 mask) noexcept {
    SystemAllocator allocator;
    {
        NamePool pool(allocator);
        NamePoolConfig config;
        config.hashMask = mask;
        REQUIRE(pool.Initialize(config));
        PlainList plain(allocator);
        plain.domain = pool.Stats().domain;
        RandomStream random(mask ^ 0x4E414D45, 1);
        uint32 different = 0;
        for (uint32 step = 0; step < 4'000; ++step) {
            const Text text = RandomText(random);
            if (random.NextUInt32Below(2) == 0) {
                const auto made = pool.TryIntern(text.View());
                REQUIRE(made);
                different += IsSameToken(made.Value(), plain.Intern(text.View())) ? 0 : 1;
            }

            const Text other = RandomText(random);
            Name expected;
            const bool isThere = plain.Find(other.View(), expected);
            const auto found = pool.TryFind(other.View());
            different +=
                found.IsOk() == isThere && (!found || IsSameToken(found.Value(), expected)) ? 0 : 1;

            const auto count = static_cast<uint32>(plain.rows.Size());
            const uint64 id = random.NextUInt32Below(count + 2);
            const uint32 number = random.NextUInt32Below(62);
            const bool hasIdentity = plain.FindIdentity(id, number, expected);
            const auto identity = pool.TryFindIdentity(id, number);
            different += identity.IsOk() == hasIdentity &&
                                 (!identity || IsSameToken(identity.Value(), expected))
                             ? 0
                             : 1;
        }

        for (usize at = 0; at < plain.rows.Size(); ++at) {
            different += Reads(pool, plain.TokenOf(at), plain.rows[at].text.View()) ? 0 : 1;
        }

        CHECK(different == 0);
        CHECK(plain.rows.Size() > 3 * InlineNames);
        CHECK(pool.Stats().entryCount == plain.rows.Size());
        uint32 firsts = 0;
        for (usize at = 0; at < plain.rows.Size(); ++at) {
            firsts += plain.rows[at].comparison == at + 1 ? 1 : 0;
        }

        // 모든 이름이 부딪치면 하나뿐인 줄에 모두 있다. base의 줄에는 base마다 하나다.
        const uint64 displays = detail::NamePoolTestAccess::LongestDisplayChain(pool);
        const uint64 bases = detail::NamePoolTestAccess::LongestBaseChain(pool);
        CHECK(mask != 0 || (displays == plain.rows.Size() && bases == firsts));
        CHECK(mask != NumericLimits<uint64>::Max() || (displays < 20 && bases < 20));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace

TEST(NamePoolTable_AgreesWithAPlainList) {
    AgreesWithAPlainList(NumericLimits<uint64>::Max());
}

TEST(NamePoolTable_AgreesWhenEveryNameCollides) {
    AgreesWithAPlainList(0);
}

// 부딪치는 이름이 섞여 있다. 넣을 때와 찾을 때 mask를 거는 차례가 다르면 여기서 틀린다.
TEST(NamePoolTable_AgreesWhenHashesAreShort) {
    AgreesWithAPlainList(0x3F);
    AgreesWithAPlainList(uint64{0xFFFF} << 40);
}

// 번호만 다르든 앞부분이 다르든 줄이 길어지지 않는다.
TEST(NamePoolTable_ManyNamesKeepShortChains) {
    SystemAllocator allocator;
    for (const bool isNumbered : {true, false}) {
        NamePool pool(allocator);
        REQUIRE(pool.Initialize());
        const uint32 count = isNumbered ? 50'000 : 65'536;
        const auto text = [&](uint32 at) noexcept {
            return isNumbered ? Write("Actor_%u", at) : Write("Item%xSocket", at * 2'654'435'761u);
        };
        Array<Name> names(allocator);
        for (uint32 at = 0; at < count; ++at) {
            const auto made = pool.TryIntern(text(at).View());
            REQUIRE((made && names.TryPushBack(made.Value())));
        }

        uint32 lost = 0;
        for (uint32 at = 0; at < count; ++at) {
            const Text here = text(at);
            const auto found = pool.TryFind(here.View());
            const auto identity = pool.TryFindIdentity(names[at].id, names[at].number);
            lost += found && identity && IsSameToken(found.Value(), names[at]) &&
                            IsSameToken(identity.Value(), names[at]) &&
                            names[at].displayId == at + 1 && Reads(pool, names[at], here.View())
                        ? 0
                        : 1;
        }

        CHECK(lost == 0);
        CHECK(pool.Stats().entryCount == count);
        CHECK(detail::NamePoolTestAccess::LongestDisplayChain(pool) < 24);
        CHECK(detail::NamePoolTestAccess::LongestBaseChain(pool) < 24);
        if (!isNumbered) {
            CHECK(pool.TryIntern(StringView("One more")).Error() == ErrorCode::CapacityExceeded);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 칸을 더하는 자리마다 앞의 이름을 모두 다시 찾는다. 표의 byte는 그때만 는다.
TEST(NamePoolTable_GrowsAtPowersOfTwo) {
    SystemAllocator allocator;
    {
        NamePool pool(allocator);
        REQUIRE(pool.Initialize());
        Name names[600];
        usize expected = 0;
        for (uint32 count = 1; count <= 600; ++count) {
            const auto made = pool.TryIntern(Write("Part_%u", count).View());
            REQUIRE(made);
            names[count - 1] = made.Value();
            const uint32 before = count - 1;
            if (before >= InlineNames && (before & (before - 1)) == 0) {
                expected += before * SlotBytes;
            }

            CHECK(pool.Stats().indexBytes == expected);
            uint32 lost = 0;
            for (uint32 at = 0; at < count; ++at) {
                const Text text = Write("Part_%u", at + 1);
                const auto found = pool.TryFind(text.View());
                lost += found && IsSameToken(found.Value(), names[at]) &&
                                Reads(pool, names[at], text.View())
                            ? 0
                            : 1;
            }

            REQUIRE(lost == 0);
        }

        CHECK(expected == (64 + 128 + 256 + 512) * SlotBytes);
        // 게시한 수보다 큰 순번은 읽지 않는다.
        Name forged = names[0];
        forged.displayId = 601;
        CHECK(pool.Acquire(forged).Error() == ErrorCode::StaleHandle);
        forged.displayId = NumericLimits<uint64>::Max();
        CHECK(pool.Acquire(forged).Error() == ErrorCode::StaleHandle);
        CHECK(pool.TryFindIdentity(601, 1).Error() == ErrorCode::NotFound);
        CHECK(pool.TryFindIdentity(NumericLimits<uint64>::Max(), 1).Error() == ErrorCode::NotFound);
        // 표시로만 쓰인 id다.
        CHECK(pool.TryFindIdentity(names[7].displayId, names[7].number).Error() ==
              ErrorCode::NotFound);

        // 닫았다 다시 열면 처음부터다.
        REQUIRE(pool.Shutdown());
        CHECK((pool.Stats().indexBytes == 0 && allocator.Stats().liveAllocations == 0));
        REQUIRE(pool.Initialize());
        CHECK(pool.Acquire(names[70]).Error() == ErrorCode::StaleHandle);
        for (uint32 at = 0; at < 70; ++at) {
            const auto made = pool.TryIntern(Write("Again_%u", at).View());
            REQUIRE((made && made.Value().displayId == at + 1));
        }

        CHECK(pool.Stats().indexBytes == InlineNames * SlotBytes);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 이름의 것이든 표의 것이든 할당이 실패하면 알리고, 게시한 것은 그대로다.
TEST(NamePoolTable_FailedAllocationsLoseNothing) {
    SystemAllocator allocator;
    for (const uint64 failing : {uint64{1}, uint64{2}}) {
        rocks::test::NFailAllocator faults(allocator);
        NamePool pool(faults);
        REQUIRE(pool.Initialize());
        for (uint32 count = 0; count <= 2 * InlineNames; ++count) {
            const Text text = Write("Bone_%u", count);
            const bool grows = count >= InlineNames && (count & (count - 1)) == 0;
            if (failing == 1 || grows) {
                const NamePoolStats before = pool.Stats();
                const uint64 live = allocator.Stats().liveAllocations;
                faults.FailOnAttempt(failing);
                CHECK(pool.TryIntern(text.View()).Error() == ErrorCode::OutOfMemory);
                CHECK(faults.Attempts() == failing);
                faults.DisableFailure();
                const NamePoolStats after = pool.Stats();
                CHECK((after.entryCount == before.entryCount && after.pendingEntries == 0 &&
                       after.storageBytes == before.storageBytes &&
                       after.pendingStorageBytes == 0 && after.activeOperations == 0 &&
                       after.indexBytes == before.indexBytes));
                CHECK(allocator.Stats().liveAllocations == live);
                CHECK(pool.TryFind(text.View()).Error() == ErrorCode::NotFound);
            }

            REQUIRE(pool.TryIntern(text.View()));
            for (uint32 at = 0; at <= count; ++at) {
                CHECK(pool.TryFind(Write("Bone_%u", at).View()));
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

// triggerBytes만큼 할당하는 동안과 쓰지 않은 것을 놓는 동안 같은 pool을 부른다.
class ReentrantAllocator final : public Allocator {
public:
    explicit ReentrantAllocator(Allocator& backing) noexcept : backing_(backing) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (failBytes != 0 && bytes == failBytes) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        if (pool != nullptr && (triggerBytes == 0 || bytes == triggerBytes) && !isInside_) {
            isInside_ = true;
            ++calls;
            for (uint32 at = 0; at < internCount; ++at) {
                CHECK(pool->TryIntern(Write("Inner_%u", at).View()));
            }

            if (sameText) {
                CHECK(pool->TryIntern(StringView("Outer")));
            }

            if (closes) {
                CHECK(pool->Shutdown().Error() == ErrorCode::Busy);
            }

            isInside_ = false;
        }

        return backing_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        if (pool != nullptr && watchesFrees && !isInside_) {
            isInside_ = true;
            const NamePoolStats stats = pool->Stats();
            busyFrees += stats.activeOperations == 1 ? 1 : 0;
            reclaimedFrees += stats.reclaiming && stats.indexBytes == reclaimedBytes ? 1 : 0;
            if (usesFrees) {
                CHECK(pool->TryIntern(StringView("Late")));
                CHECK(pool->Shutdown().Error() == ErrorCode::Busy);
                usesFrees = false;
            }

            isInside_ = false;
        }

        return backing_.Deallocate(address);
    }

    NamePool* pool = nullptr;
    uint32 internCount = 0;
    bool sameText = false;
    bool closes = false;
    bool watchesFrees = true;
    bool usesFrees = false;
    usize triggerBytes = InlineNames * SlotBytes; // 0이면 다음 할당이다
    usize failBytes = 0;
    usize reclaimedBytes = 0;
    uint32 calls = 0;
    uint32 busyFrees = 0;
    uint32 reclaimedFrees = 0;

private:
    Allocator& backing_;
    bool isInside_ = false;
};

} // namespace

// 표를 할당하는 동안 같은 pool에 이름이 더해지고, 같은 이름이 더해지고, 닫힌다.
TEST(NamePoolTable_AllocationsMayCallThePool) {
    SystemAllocator allocator;
    struct Case {
        uint32 internCount;
        bool sameText;
        bool closes;
        uint32 unused; // 게시하지 못하고 놓은 것(이름과 표)
    };

    // 안쪽이 표를 먼저 단다, 안쪽이 다음 표까지 채운다, 다음 표까지 달아 둔다, 같은 이름을 넣는다,
    // 닫는다.
    constexpr Case Cases[] = {{1, false, false, 1}, {64, false, false, 1}, {65, false, false, 1},
                              {0, true, false, 2},  {0, false, true, 2},   {3, false, true, 2}};
    for (const Case& test : Cases) {
        ReentrantAllocator reentrant(allocator);
        NamePool pool(reentrant);
        REQUIRE(pool.Initialize());
        for (uint32 at = 0; at < InlineNames; ++at) {
            REQUIRE(pool.TryIntern(Write("First_%u", at).View()));
        }

        reentrant.pool = &pool;
        reentrant.internCount = test.internCount;
        reentrant.sameText = test.sameText;
        reentrant.closes = test.closes;
        const auto outer = pool.TryIntern(StringView("Outer"));
        CHECK((reentrant.calls == 1 && reentrant.busyFrees == test.unused));
        reentrant.watchesFrees = false;
        CHECK((pool.Stats().activeOperations == 0 && pool.Stats().pendingEntries == 0 &&
               pool.Stats().pendingStorageBytes == 0));
        if (test.closes) {
            CHECK(outer.Error() == ErrorCode::ShuttingDown);
        } else {
            REQUIRE(outer);
            CHECK(Reads(pool, outer.Value(), StringView("Outer")));
            const uint64 count = InlineNames + test.internCount + 1;
            CHECK(pool.Stats().entryCount == count);
            for (uint32 at = 0; at < InlineNames; ++at) {
                CHECK(pool.TryFind(Write("First_%u", at).View()));
            }

            for (uint32 at = 0; at < test.internCount; ++at) {
                CHECK(pool.TryFind(Write("Inner_%u", at).View()));
            }

            const usize segments = count > 2 * InlineNames ? 3 : 1;
            CHECK(pool.Stats().indexBytes == segments * InlineNames * SlotBytes);
        }

        REQUIRE(pool.Shutdown());
        CHECK(allocator.Stats().liveAllocations == 0);
    }
}

// 처음에는 표가 모자라지 않았는데, 이름을 할당하는 동안 안쪽이 마지막 칸을 채운다.
TEST(NamePoolTable_NameAllocationFillsTheLastSlot) {
    SystemAllocator allocator;
    ReentrantAllocator reentrant(allocator);
    NamePool pool(reentrant);
    REQUIRE(pool.Initialize());
    for (uint32 at = 0; at < InlineNames - 1; ++at) {
        REQUIRE(pool.TryIntern(Write("First_%u", at).View()));
    }

    reentrant.pool = &pool;
    reentrant.triggerBytes = 0;
    reentrant.internCount = 1;
    const auto outer = pool.TryIntern(StringView("Outer"));
    // 이름의 할당과 표의 할당에서 한 번씩 불린다. 둘째의 안쪽 이름은 이미 있다.
    CHECK((reentrant.calls == 2 && reentrant.busyFrees == 0));
    REQUIRE(outer);
    CHECK((outer.Value().displayId == InlineNames + 1 && pool.TryFind(StringView("Inner_0"))));
    CHECK(pool.Stats().indexBytes == InlineNames * SlotBytes);

    // 회수하는 동안 떼어 낸 표의 byte가 그대로 보인다. 이름 65개와 표 하나를 놓는다.
    reentrant.reclaimedBytes = InlineNames * SlotBytes;
    REQUIRE(pool.Shutdown());
    CHECK(reentrant.reclaimedFrees == InlineNames + 2);
    CHECK((pool.Stats().indexBytes == 0 && allocator.Stats().liveAllocations == 0));
}

// 첫 표를 얻는 동안 안쪽이 그 표를 달고 채운다. 다음 표를 얻지 못하면 처음 것과 이름을 놓는다.
TEST(NamePoolTable_SecondTableFails) {
    SystemAllocator allocator;
    ReentrantAllocator reentrant(allocator);
    NamePool pool(reentrant);
    REQUIRE(pool.Initialize());
    for (uint32 at = 0; at < InlineNames; ++at) {
        REQUIRE(pool.TryIntern(Write("First_%u", at).View()));
    }

    reentrant.pool = &pool;
    reentrant.internCount = InlineNames;
    reentrant.failBytes = 2 * InlineNames * SlotBytes;
    CHECK(pool.TryIntern(StringView("Outer")).Error() == ErrorCode::OutOfMemory);
    CHECK((reentrant.calls == 1 && reentrant.busyFrees == 2));
    const NamePoolStats stats = pool.Stats();
    CHECK((stats.entryCount == 2 * InlineNames && stats.activeOperations == 0 &&
           stats.pendingEntries == 0 && stats.pendingStorageBytes == 0 &&
           stats.indexBytes == InlineNames * SlotBytes));
    CHECK(allocator.Stats().liveAllocations == 2 * InlineNames + 1);
    CHECK(pool.TryFind(StringView("Outer")).Error() == ErrorCode::NotFound);

    reentrant.failBytes = 0;
    CHECK(pool.TryIntern(StringView("Outer")));
    reentrant.watchesFrees = false;
    REQUIRE(pool.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 이름을 게시한 뒤 쓰지 않은 표를 놓는 콜백이 이름을 더하고 pool을 닫는다. 게시한 것은 성공이다.
TEST(NamePoolTable_UnusedTableIsFreedAfterPublishing) {
    SystemAllocator allocator;
    ReentrantAllocator reentrant(allocator);
    NamePool pool(reentrant);
    REQUIRE(pool.Initialize());
    for (uint32 at = 0; at < InlineNames; ++at) {
        REQUIRE(pool.TryIntern(Write("First_%u", at).View()));
    }

    reentrant.pool = &pool;
    reentrant.internCount = 1;
    reentrant.usesFrees = true;
    const auto outer = pool.TryIntern(StringView("Outer"));
    CHECK((outer && outer.Value().displayId == InlineNames + 2));
    CHECK((!reentrant.usesFrees && reentrant.busyFrees == 1));
    CHECK((pool.Stats().entryCount == InlineNames + 3 && !pool.Stats().accepting));
    // 닫힌 pool은 잘못된 UTF-8도 닫혔다고 답한다.
    CHECK(pool.TryIntern(StringView("\xff", 1)).Error() == ErrorCode::ShuttingDown);
    REQUIRE(pool.Shutdown());
    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

constexpr uint32 Workers = 8;
constexpr uint32 WorkerNames = 1'500;
constexpr uint32 JoinBudgetMs = 60'000;

// 이름의 할당 Workers개가 모두 온 뒤에 놓아준다. 그래서 모두가 같은 표가 없다고 본다.
class GatheringAllocator final : public Allocator {
public:
    explicit GatheringAllocator(Allocator& backing) noexcept : backing_(backing) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        {
            platform::LockGuard lock(gate_);
            if (gathers && arrived_ < Workers && ++arrived_ == Workers) {
                all_.Signal();
            }
        }

        if (gathers && all_.Wait(JoinBudgetMs) != platform::WaitResult::Signaled) {
            platform::Fatal("Name table test allocations did not gather");
        }

        return backing_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return backing_.Deallocate(address);
    }

    bool gathers = false;

private:
    Allocator& backing_;
    platform::Mutex gate_;
    platform::ManualResetEvent all_;
    uint32 arrived_ = 0;
};

struct Job {
    NamePool* pool = nullptr;
    uint32 worker = 0;
    uint32 failed = 0;
};

// 절반은 모두가 넣는 이름이고 절반은 자기만 넣는 이름이다. 첫 이름은 자기 것이다.
Text JobText(uint32 worker, uint32 at) noexcept {
    return at % 2 == 1 ? Write("Shared_%u", at) : Write("Own%u_%u", worker, at);
}

void RunJob(void* context) noexcept {
    Job& job = *static_cast<Job*>(context);
    for (uint32 at = 0; at < WorkerNames; ++at) {
        const Text text = JobText(job.worker, at);
        const auto made = job.pool->TryIntern(text.View());
        job.failed += made && Reads(*job.pool, made.Value(), text.View()) ? 0 : 1;
    }
}

} // namespace

TEST(NamePoolTable_ThreadsCrossTheSameEdges) {
    SystemAllocator allocator;
    {
        GatheringAllocator gathering(allocator);
        NamePool pool(gathering);
        REQUIRE(pool.Initialize());
        for (uint32 at = 0; at < InlineNames; ++at) {
            REQUIRE(pool.TryIntern(Write("First_%u", at).View()));
        }

        gathering.gathers = true;
        Job jobs[Workers];
        platform::Thread threads[Workers];
        for (uint32 worker = 0; worker < Workers; ++worker) {
            jobs[worker] = Job{.pool = &pool, .worker = worker};
            if (threads[worker].Start(RunJob, &jobs[worker]) != platform::ThreadStatus::Success) {
                platform::Fatal("Name table test thread did not start");
            }
        }

        for (uint32 worker = 0; worker < Workers; ++worker) {
            if (threads[worker].WaitForCompletion(JoinBudgetMs) != platform::WaitResult::Signaled ||
                threads[worker].Join() != platform::ThreadStatus::Success) {
                platform::Fatal("Name table test thread did not finish");
            }

            CHECK(jobs[worker].failed == 0);
        }

        const uint64 count = InlineNames + WorkerNames / 2 + Workers * (WorkerNames / 2);
        const NamePoolStats stats = pool.Stats();
        CHECK((stats.entryCount == count && stats.activeOperations == 0 &&
               stats.pendingEntries == 0 && stats.pendingStorageBytes == 0));
        // 64부터 4,096까지의 조각이 하나씩이고 버린 것은 남지 않았다.
        CHECK(stats.indexBytes == (8'192 - InlineNames) * SlotBytes);
        CHECK(allocator.Stats().liveAllocations == count + 7);
        HashSet<uint64> ids(allocator);
        for (uint32 worker = 0; worker < Workers; ++worker) {
            for (uint32 at = 0; at < WorkerNames; ++at) {
                const auto found = pool.TryFind(JobText(worker, at).View());
                REQUIRE(found);
                CHECK(found.Value().displayId <= count);
                // 함께 넣은 이름은 누가 찾아도 같은 것이다.
                const bool isFirst = worker == 0 || at % 2 == 0;
                CHECK(Adds(ids, found.Value().displayId) == isFirst);
            }
        }

        CHECK(ids.Count() == count - InlineNames);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 순번과 번호가 모두 작은 수여도 이름의 hash가 겹치지 않는다.
TEST(NameHash_SmallIdsAndNumbersStayApart) {
    SystemAllocator allocator;
    HashSet<uint64> hashes(allocator);
    constexpr uint32 Side = 200;
    for (uint32 id = 1; id <= Side; ++id) {
        for (uint32 number = 0; number < Side; ++number) {
            const Name name{1, id, id + number * Side, number, NameKind::Normal};
            REQUIRE(name.IsValid());
            CHECK(Adds(hashes, Hash<Name>{}(name)));
        }
    }

    CHECK(hashes.Count() == Side * Side);
}

} // namespace rocks::name_pool_table_tests_file
