#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Core/Diagnostics/LogEvent.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/SystemAllocator.h>

// 고리 로그 sink 시험이다(Docs/Design/UiToolkit 37.2절): 오래된 순 읽기, 가득 차면 가장 오래된 것을
// 덮음, 판이 같으면 읽지 않음, Clear, 여러 줄 메시지, capacity 0 거부, 할당 실패.

namespace rocks {

namespace {

constexpr usize RingTestCapacity = 3;

LogEvent MakeRingEvent(LogLevel level, StringView category, StringView message) noexcept {
    LogEvent event;
    event.level = level;
    event.category = category;
    event.message = message;
    return event;
}

} // namespace

TEST(RingLogSinkKeepsNewestEntriesInOrder) {
    SystemAllocator allocator;
    auto made = RingLogSink::Create(allocator, RingTestCapacity);
    REQUIRE(made);
    RingLogSink& sink = *made.Value();
    uint64 revision = 0;
    Array<RingLogEntry> entries(allocator);
    REQUIRE(sink.Read(revision, entries));
    CHECK(entries.IsEmpty());
    // 판이 같으면 읽지 않는다.
    auto again = sink.Read(revision, entries);
    REQUIRE(again);
    CHECK(!again.Value());

    const StringView messages[] = {"one", "two", "three", "four\nfive"};
    for (StringView message : messages) {
        REQUIRE(sink.Write(MakeRingEvent(LogLevel::Warning, "Test.Ring", message)));
    }

    auto read = sink.Read(revision, entries);
    REQUIRE(read && read.Value());
    REQUIRE(entries.Size() == RingTestCapacity);
    CHECK(entries[0].message.View() == "two" && entries[0].sequence == 2);
    CHECK(entries[2].message.View() == "four\nfive" && entries[2].sequence == 4);
    CHECK(entries[1].level == LogLevel::Warning && entries[1].category.View() == "Test.Ring");

    // Clear는 비우고 판을 올린다. 순서 번호는 이어진다.
    sink.Clear();
    read = sink.Read(revision, entries);
    REQUIRE(read && read.Value());
    CHECK(entries.IsEmpty());
    REQUIRE(sink.Write(MakeRingEvent(LogLevel::Info, "Test.Ring", "after")));
    read = sink.Read(revision, entries);
    REQUIRE(read && read.Value() && entries.Size() == 1);
    CHECK(entries[0].sequence == 5);
}

// 한 줄씩 덧붙여 읽어도 읽는 쪽 배열은 두 배로 자란다(정확한 크기로 매번 다시 잡지 않는다 —
// Output Log가 tick마다 쥔 항목 전체를 옮기지 않게).
TEST(RingLogSinkReadSinceGrowsTheOutputGeometrically) {
    constexpr usize GrowthAppends = 1000;
    constexpr usize GrowthReallocationLimit = 12;
    SystemAllocator allocator;
    auto made = RingLogSink::Create(allocator, RingTestCapacity);
    REQUIRE(made);
    RingLogSink& sink = *made.Value();
    Array<RingLogEntry> entries(allocator);
    uint64 epoch = 0;
    uint64 last = 0;
    usize reallocations = 0;
    for (usize i = 0; i < GrowthAppends; ++i) {
        REQUIRE(sink.Write(MakeRingEvent(LogLevel::Info, "Test.Ring", "line")));
        const usize capacity = entries.Capacity();
        auto read = sink.ReadSince(last, epoch, entries);
        REQUIRE(read && entries.Size() == i + 1);
        last = entries[entries.Size() - 1].sequence;
        if (entries.Capacity() != capacity) {
            ++reallocations;
        }
    }

    CHECK(reallocations <= GrowthReallocationLimit);
}

TEST(RingLogSinkRejectsZeroCapacityAndReportsAllocationFailure) {
    SystemAllocator allocator;
    CHECK(RingLogSink::Create(allocator, 0).Error() == ErrorCode::InvalidArgument);
    test::NFailAllocator failing(allocator);
    auto made = RingLogSink::Create(failing, RingTestCapacity);
    REQUIRE(made);
    RingLogSink& sink = *made.Value();
    Array<RingLogEntry> entries(allocator);
    uint64 revision = 0;
    REQUIRE(sink.Read(revision, entries));

    // 새 자리의 글자 복사가 실패하면 넣지 않은 것으로 되돌린다(판 그대로).
    failing.FailOnAttempt(1);
    CHECK(sink.Write(MakeRingEvent(LogLevel::Error, "Test.Ring", "lost")).Error() ==
          ErrorCode::OutOfMemory);
    failing.DisableFailure();
    auto unchanged = sink.Read(revision, entries);
    REQUIRE(unchanged);
    CHECK(!unchanged.Value() && entries.IsEmpty());

    // 가득 찬 뒤 덮어쓴 자리의 복사가 실패하면 그 자리는 잃은 항목이다(가장 오래된 것은 이미
    // 사라졌다).
    for (usize i = 0; i < RingTestCapacity; ++i) {
        REQUIRE(sink.Write(MakeRingEvent(LogLevel::Info, "Test.Ring", "kept")));
    }

    failing.FailOnAttempt(1);
    CHECK(sink.Write(MakeRingEvent(LogLevel::Warning, "Test.Ring.Long.Category.Name.That.Grows",
                                   "replaced"))
              .Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    auto read = sink.Read(revision, entries);
    REQUIRE(read && read.Value() && entries.Size() == RingTestCapacity);
    CHECK(entries[RingTestCapacity - 1].lost && entries[RingTestCapacity - 1].message.IsEmpty());
    CHECK(entries[RingTestCapacity - 1].level == LogLevel::Warning);

    // Read가 실패하면 out·revision은 그대로다.
    test::NFailAllocator failingOut(allocator);
    Array<RingLogEntry> other(failingOut);
    REQUIRE(sink.Write(MakeRingEvent(LogLevel::Info, "Test.Ring", "new")));
    uint64 otherRevision = 0;
    failingOut.FailOnAttempt(1);
    CHECK(sink.Read(otherRevision, other).Error() == ErrorCode::OutOfMemory);
    CHECK(otherRevision == 0 && other.IsEmpty());
}

// ReadSince는 새 항목만 덧붙이고(Docs/Design/UiToolkit 50.6절), 덮어써 버린 앞을 가장 오래된
// 번호로 알리며, Clear 뒤에는 reset으로 모두 준다. 실패하면 out·clearEpoch는 그대로다.
TEST(RingLogSinkReadSinceAppendsOnlyNewEntries) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    auto made = RingLogSink::Create(allocator, RingTestCapacity);
    REQUIRE(made);
    RingLogSink& sink = *made.Value();
    Array<RingLogEntry> entries(failing);
    uint64 epoch = 0;

    // 처음 읽기는 reset이다(빈 sink — 가장 오래된 번호는 다음에 받을 번호).
    auto read = sink.ReadSince(0, epoch, entries);
    REQUIRE(read);
    CHECK(read.Value().reset && read.Value().added == 0 && read.Value().oldestSequence == 1);
    CHECK(epoch != 0 && entries.IsEmpty());

    REQUIRE(sink.Write(MakeRingEvent(LogLevel::Info, "Test.Ring", "one")));
    REQUIRE(sink.Write(MakeRingEvent(LogLevel::Info, "Test.Ring", "two")));
    read = sink.ReadSince(0, epoch, entries);
    REQUIRE(read && !read.Value().reset && read.Value().added == 2);
    REQUIRE(entries.Size() == 2);
    CHECK(entries[1].message.View() == "two" && entries[1].sequence == 2);

    // 새 항목이 없으면 아무것도 덧붙이지 않는다.
    read = sink.ReadSince(2, epoch, entries);
    REQUIRE(read && read.Value().added == 0 && entries.Size() == 2);

    // 가득 차 덮어쓰면 가장 오래된 번호가 올라간다(읽는 쪽이 앞을 뺀다). 새 것만 덧붙인다.
    const StringView more[] = {"three", "four", "five"};
    for (StringView message : more) {
        REQUIRE(sink.Write(MakeRingEvent(LogLevel::Warning, "Test.Ring", message)));
    }

    read = sink.ReadSince(2, epoch, entries);
    REQUIRE(read && read.Value().added == RingTestCapacity);
    CHECK(read.Value().oldestSequence == 3);
    REQUIRE(entries.Size() == 2 + RingTestCapacity);
    CHECK(entries[2].sequence == 3 && entries[4].message.View() == "five");

    // 기준 번호가 고리 가운데면 그 뒤만 준다(이분 탐색).
    Array<RingLogEntry> tail(allocator);
    read = sink.ReadSince(4, epoch, tail);
    REQUIRE(read && read.Value().added == 1 && tail.Size() == 1 && tail[0].sequence == 5);

    // 덧붙이다 실패하면 덧붙인 것을 되돌린다.
    REQUIRE(sink.Write(MakeRingEvent(LogLevel::Info, "Test.Ring", "six")));
    failing.FailOnAttempt(1);
    CHECK(sink.ReadSince(5, epoch, entries).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(entries.Size() == 2 + RingTestCapacity);

    // Clear 뒤에는 reset이고 out을 모든 항목으로 바꾼다. 실패하면 clearEpoch·out 그대로다.
    sink.Clear();
    REQUIRE(sink.Write(MakeRingEvent(LogLevel::Info, "Test.Ring", "after")));
    const uint64 before = epoch;
    failing.FailOnAttempt(1);
    CHECK(sink.ReadSince(6, epoch, entries).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(epoch == before && entries.Size() == 2 + RingTestCapacity);
    read = sink.ReadSince(6, epoch, entries);
    REQUIRE(read && read.Value().reset && read.Value().added == 1);
    CHECK(epoch != before && entries.Size() == 1 && entries[0].message.View() == "after");
    CHECK(read.Value().oldestSequence == entries[0].sequence);
}

} // namespace rocks
