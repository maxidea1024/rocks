#include "CapturedLogs.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <RenderBase/PipelineCreationFrame.h>
#include <RenderBase/PipelineCreationLog.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// 파이프라인 만들기 기록 시험이다(Docs/Design/PipelinePrewarm 4장). 시간은 시험이 준 값이다.

using namespace rocks;

namespace pipeline_creation_log_tests_file {

using render::PipelineCreationCause;
using render::PipelineCreationLog;
using render::PipelineCreationRecord;
using render::PipelineCreationSettings;
using render::PipelineCreationStats;

constexpr uint64 Ms = 1'000'000;

PipelineCreationRecord Record(uint64 driver, uint64 blocked,
                              PipelineCreationCause cause = PipelineCreationCause::Missed,
                              const char* name = "TestVS") noexcept {
    PipelineCreationRecord record;
    record.cause = cause;
    record.driverNanoseconds = driver;
    record.blockedNanoseconds = blocked;
    (void)snprintf(record.shaders[0], sizeof(record.shaders[0]), "%s", name);
    return record;
}

TEST(PipelineCreationLog_CountsCausesAndTimes) {
    PipelineCreationLog log;
    CHECK(log.Stats() == PipelineCreationStats{});
    log.Add(Record(5 * Ms, 5 * Ms));
    log.Add(Record(9 * Ms, 2 * Ms, PipelineCreationCause::Late));
    log.Add(Record(7 * Ms, 0, PipelineCreationCause::Prewarm));
    log.Add(Record(1 * Ms, 0, PipelineCreationCause::Prewarm));
    PipelineCreationRecord refused = Record(3 * Ms, 3 * Ms);
    refused.created = false;
    log.Add(refused);

    const PipelineCreationStats stats = log.Stats();
    CHECK(stats.created[0] == 1 && stats.created[1] == 1 && stats.created[2] == 2);
    CHECK(stats.Created() == 4 && stats.failed == 1);
    CHECK(stats.driverNanoseconds == 25 * Ms && stats.driverNanosecondsMax == 9 * Ms);
    CHECK(stats.blockedNanoseconds == 10 * Ms && stats.blockedNanosecondsMax == 5 * Ms);
    // 모두 기본 한도(20 ms)보다 짧고 프레임 밖이다.
    CHECK(stats.hitches == 0 && stats.creatingFrames == 0 && stats.quietFrames == 0);

    log.Clear();
    CHECK(log.Stats() == PipelineCreationStats{});
    PipelineCreationRecord none[1];
    CHECK(log.Slowest(none) == 0);
}

// 드라이버 시간이 긴 차례로 정해진 수만 남긴다. 같은 시간이면 먼저 온 것이 앞이다.
TEST(PipelineCreationLog_KeepsTheSlowest) {
    PipelineCreationLog log;
    constexpr usize Count = PipelineCreationLog::SlowestCount;
    // 1, 3, 5, … 다음에 2, 4, 6, …이다.
    for (uint64 value = 1; value <= 2 * Count; value += 2) {
        log.Add(Record(value, 0));
    }

    for (uint64 value = 2; value <= 2 * Count; value += 2) {
        log.Add(Record(value, 0));
    }

    log.Add(Record(Count + 5, 0, PipelineCreationCause::Missed, "Second"));
    PipelineCreationRecord slowest[Count + 1];
    REQUIRE(log.Slowest(slowest) == Count);
    // 가장 긴 것부터이고, 같은 값 하나가 끼었으므로 가장 짧은 하나가 밀려났다.
    CHECK(slowest[0].driverNanoseconds == 2 * Count);
    CHECK(slowest[Count - 1].driverNanoseconds == Count + 2);
    usize same = 0;
    for (usize index = 1; index < Count; ++index) {
        CHECK(slowest[index - 1].driverNanoseconds >= slowest[index].driverNanoseconds);
        same =
            slowest[index].driverNanoseconds == slowest[index - 1].driverNanoseconds ? index : same;
    }

    REQUIRE(same != 0);
    CHECK(StringView(slowest[same - 1].shaders[0]) == "TestVS");
    CHECK(StringView(slowest[same].shaders[0]) == "Second");

    // 담을 자리보다 많이 적지 않는다.
    PipelineCreationRecord two[2];
    REQUIRE(log.Slowest(two) == 2);
    CHECK(two[1].driverNanoseconds == 2 * Count - 1);
}

// 같은 번호의 시간은 더하고, 다음 번호가 오면 앞 프레임을 닫는다.
TEST(PipelineCreationLog_SplitsFrames) {
    PipelineCreationLog log;
    log.BeginFrame(4);
    log.Add(Record(3 * Ms, 2 * Ms));
    log.EndFrame(10 * Ms);
    log.BeginFrame(4);
    log.Add(Record(1 * Ms, 1 * Ms));
    log.EndFrame(5 * Ms);
    // 아직 닫히지 않았다.
    CHECK(log.Stats().creatingFrames == 0);

    log.BeginFrame(5);
    // 안에서 또 열면 바깥 것만 잰다.
    log.BeginFrame(5);
    log.EndFrame(100 * Ms);
    log.EndFrame(6 * Ms);
    // 프레임 밖에서 만든 것은 다음 프레임에 넣지 않는다.
    log.Add(Record(8 * Ms, 8 * Ms));
    log.BeginFrame(6);
    log.EndFrame(2 * Ms);
    log.BeginFrame(7);
    log.EndFrame(0);

    const PipelineCreationStats stats = log.Stats();
    CHECK(stats.creatingFrames == 1 && stats.creatingFrameNanoseconds == 15 * Ms &&
          stats.creatingBlockedNanoseconds == 3 * Ms);
    CHECK(stats.quietFrames == 2 && stats.quietFrameNanoseconds == 8 * Ms);
    CHECK(stats.CreatingFrameRest() == 12 * Ms && stats.QuietFrameAverage() == 4 * Ms);

    PipelineCreationRecord slowest[3];
    REQUIRE(log.Slowest(slowest) == 3);
    CHECK(slowest[0].frame == 0 && slowest[1].frame == 4 && slowest[2].frame == 4);

    // 나눌 프레임이 없으면 0이다.
    CHECK(PipelineCreationStats{}.CreatingFrameRest() == 0 &&
          PipelineCreationStats{}.QuietFrameAverage() == 0);
}

// 미리 만든 것을 처음 쓴 프레임은 조용한 프레임과 나눈다. 미리 만든 것 자체는 어느 프레임의 것도
// 아니다.
TEST(PipelineCreationLog_SplitsFirstUses) {
    PipelineCreationLog log;
    log.BeginFrame(1);
    log.Add(Record(7 * Ms, 0, PipelineCreationCause::Prewarm));
    log.EndFrame(2 * Ms);
    log.BeginFrame(2);
    log.NoteFirstUse();
    log.NoteFirstUse();
    log.EndFrame(9 * Ms);
    // 만들기도 하고 처음 쓰기도 했으면 만든 프레임이다.
    log.BeginFrame(3);
    log.NoteFirstUse();
    log.Add(Record(3 * Ms, 3 * Ms));
    log.EndFrame(20 * Ms);
    // 프레임 밖에서 쓴 것은 다음 프레임에 넣지 않는다.
    log.NoteFirstUse();
    log.BeginFrame(4);
    log.EndFrame(4 * Ms);
    log.BeginFrame(5);
    log.EndFrame(0);

    const PipelineCreationStats stats = log.Stats();
    CHECK(stats.firstUses == 4 && stats.firstUseFrames == 1);
    CHECK(stats.firstUseFrameNanoseconds == 9 * Ms && stats.FirstUseFrameAverage() == 9 * Ms);
    CHECK(stats.creatingFrames == 1 && stats.creatingFrameNanoseconds == 20 * Ms);
    CHECK(stats.quietFrames == 2 && stats.quietFrameNanoseconds == 6 * Ms);
    CHECK(PipelineCreationStats{}.FirstUseFrameAverage() == 0);
    PipelineCreationRecord slowest[2];
    REQUIRE(log.Slowest(slowest) == 2);
    CHECK(slowest[0].frame == 0 && slowest[1].frame == 3);
}

TEST(PipelineCreationLog_FrameScope) {
    PipelineCreationLog log;
    {
        render::PipelineCreationFrame none(nullptr, 1);
        render::PipelineCreationFrame frame(&log, 9);
        log.Add(Record(1, 1));
    }

    {
        render::PipelineCreationFrame next(&log, 10);
    }

    CHECK(log.Stats().creatingFrames == 1 && log.Stats().quietFrames == 0);
    PipelineCreationRecord slowest[1];
    REQUIRE(log.Slowest(slowest) == 1);
    CHECK(slowest[0].frame == 9);
}

// 한도 이상 막히면 센다. 경고는 처음 8번과 그 뒤 60번마다다.
TEST(PipelineCreationLog_WarnsAboutHitches) {
    render::testing::CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    PipelineCreationLog log;
    log.ApplySettings({.hitchThresholdMs = 3});
    log.Add(Record(9 * Ms, 3 * Ms - 1));
    CHECK(log.Stats().hitches == 0 && captured.CountAll(LogLevel::Warning) == 0);
    for (uint32 index = 0; index < 120; ++index) {
        log.Add(Record(3 * Ms, 3 * Ms));
        if (index == 7 || index == 58) {
            CHECK(captured.CountAll(LogLevel::Warning) == 8);
        }
    }

    CHECK(log.Stats().hitches == 120 && captured.CountAll(LogLevel::Warning) == 10);

    // 0이면 세지도 경고하지도 않는다.
    log.ApplySettings({.hitchThresholdMs = 0});
    log.Add(Record(900 * Ms, 900 * Ms));
    CHECK(log.Stats().hitches == 120 && captured.CountAll(LogLevel::Warning) == 10);
}

// 보고는 켤 때 한 번이다. 만든 것이 없으면 합계를 적지 않는다.
TEST(PipelineCreationLog_ReportsOnce) {
    render::testing::CapturedLogs captured;
    LogInstallScope installed(captured.logs);
    PipelineCreationLog log;
    log.ReportTotals();
    CHECK(captured.CountAll(LogLevel::Info) == 0);

    log.Add(Record(2 * Ms, 2 * Ms));
    log.Add(Record(1 * Ms, 1 * Ms));
    log.ReportTotals();
    CHECK(captured.CountAll(LogLevel::Info) == 1);
    log.ApplySettings({.report = true});
    // 합계, 프레임, 느린 것 둘이다.
    CHECK(captured.CountAll(LogLevel::Info) == 5);
    log.ApplySettings({.report = true});
    CHECK(captured.CountAll(LogLevel::Info) == 5);
    log.ApplySettings({.report = false});
    log.ApplySettings({.report = true});
    CHECK(captured.CountAll(LogLevel::Info) == 9);
}

} // namespace pipeline_creation_log_tests_file
