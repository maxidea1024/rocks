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

} // namespace rocks
