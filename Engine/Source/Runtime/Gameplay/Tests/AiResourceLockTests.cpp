#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Gameplay/Ai/AiRequestPriority.h>
#include <Gameplay/Ai/AiResourceLock.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <string.h>

// AI 자원 잠금 값 시험이다(Docs/Design/AiRuntime 6.5절·6.9절 — UE FAIResourceLock).
namespace rocks::test {

namespace ai_resource_lock_tests_file {

namespace {

constexpr const char* CountLimitTemplate =
    "AI resource lock count for {Priority} is already at {Limit}";
constexpr const char* OverClearTemplate =
    "AI resource lock for {Priority} is cleared more often than set";

// Error 로그 template을 센다.
class ResourceLockLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 16;
    static constexpr usize TextBytes = 128;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error && count < MaxRecords) {
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// 시험 동안 Manual LogSystem에 capture를 붙여 설치한다.
struct ResourceLockLogs {
    ResourceLockLogs() noexcept : logs(allocator, MakeConfig()) {
        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(text);
    }

    SystemAllocator allocator;
    ResourceLockLogCapture capture;
    LogSystem logs;
};

bool Describes(const AiResourceLock& lock, StringView expected) noexcept {
    SystemAllocator allocator;
    String text(allocator);
    return lock.DescribeLockPriorities(text).IsOk() && text.View() == expected;
}

} // namespace

// 6.5절: 깃발 잠금, 우선순위 이상 확인, 개수 잠금, 상한·과다 해제 Error, 강제 해제, 설명.
TEST(AiResourceLock_Flags) {
    ResourceLockLogs logs;
    LogInstallScope installed(logs.logs);

    // 깃발 잠금: 같은 우선순위를 두 번 잠가도 한 번 풀면 풀린다.
    AiResourceLock lock;
    CHECK(!lock.IsLocked());
    CHECK(!lock.UsesResourceLockCount());
    CHECK(lock.IsAvailableFor(AiRequestPriority::SoftScript));
    lock.SetLock(AiRequestPriority::Logic);
    lock.SetLock(AiRequestPriority::Logic);
    CHECK(lock.IsLocked());
    CHECK(lock.IsLockedBy(AiRequestPriority::Logic));
    CHECK(!lock.IsLockedBy(AiRequestPriority::HardScript));
    lock.ClearLock(AiRequestPriority::Logic);
    CHECK(!lock.IsLocked());

    // 우선순위 이상(자기 포함 위쪽)에 잠금이 있으면 쓸 수 없다.
    lock.SetLock(AiRequestPriority::HardScript);
    CHECK(!lock.IsAvailableFor(AiRequestPriority::SoftScript));
    CHECK(!lock.IsAvailableFor(AiRequestPriority::HardScript));
    CHECK(lock.IsAvailableFor(AiRequestPriority::Reaction));
    CHECK(lock.IsAvailableFor(AiRequestPriority::Ultimate));
    lock.SetLock(AiRequestPriority::SoftScript);
    CHECK(Describes(lock, "SoftScript, HardScript"));
    lock.ForceClearAllLocks();
    CHECK(!lock.IsLocked());
    CHECK(Describes(lock, ""));

    // 개수 잠금: 잠근 수만큼 풀어야 풀린다.
    AiResourceLock counted;
    counted.SetUseResourceLockCount(true);
    CHECK(counted.UsesResourceLockCount());
    counted.SetLock(AiRequestPriority::Reaction);
    counted.SetLock(AiRequestPriority::Reaction);
    counted.ClearLock(AiRequestPriority::Reaction);
    CHECK(counted.IsLockedBy(AiRequestPriority::Reaction));
    counted.ClearLock(AiRequestPriority::Reaction);
    CHECK(!counted.IsLocked());

    // 과다 해제는 Error이고 상태를 바꾸지 않는다.
    counted.ClearLock(AiRequestPriority::Reaction);
    CHECK(logs.Count(OverClearTemplate) == 1);
    CHECK(!counted.IsLocked());

    // 상한에서 더 잠그면 Error이고 개수는 상한에 머문다.
    for (uint32 index = 0; index <= AiResourceLock::MaxLockCount; ++index) {
        counted.SetLock(AiRequestPriority::Ultimate);
    }

    CHECK(logs.Count(CountLimitTemplate) == 1);
    for (uint32 index = 0; index < AiResourceLock::MaxLockCount - 1u; ++index) {
        counted.ClearLock(AiRequestPriority::Ultimate);
    }

    CHECK(counted.IsLockedBy(AiRequestPriority::Ultimate));
    counted.ClearLock(AiRequestPriority::Ultimate);
    CHECK(!counted.IsLocked());

    // 방식을 바꾸면 잠금이 모두 풀린다.
    counted.SetLock(AiRequestPriority::Logic);
    AiResourceLock copy = counted;
    CHECK(copy == counted);
    counted.SetUseResourceLockCount(false);
    CHECK(!counted.IsLocked());
    CHECK(!(copy == counted));
}

} // namespace ai_resource_lock_tests_file

} // namespace rocks::test
