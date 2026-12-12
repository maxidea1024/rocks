#pragma once

#include <AiTestFixtures/TestControl.h>
#include <AiTestFixtures/TestEventLog.h>

namespace rocks::ai_fixture {

// 시험 노드 notify 표지 bit다(에셋 notify 필드 — 실행 노드의 notify* 표지가 된다).
inline constexpr uint32 TestNotifyTick = 1u << 0;
inline constexpr uint32 TestNotifyTaskFinished = 1u << 1;
inline constexpr uint32 TestNotifyActivation = 1u << 2;
inline constexpr uint32 TestNotifyDeactivation = 1u << 3;
inline constexpr uint32 TestNotifyProcessed = 1u << 4;
inline constexpr uint32 TestNotifyBecomeRelevant = 1u << 5;
inline constexpr uint32 TestNotifyCeaseRelevant = 1u << 6;
// service가 OnSearchStart를 받지 않는다(기본은 받는다 — UE bNotifyOnSearch).
inline constexpr uint32 TestNotifyNoSearchStart = 1u << 7;

// 1초의 ms 수다(Tick delta 기록 단위).
inline constexpr float TestMillisecondsPerSecond = 1000.0f;

// 시험 실행 노드가 보는 기록·조종 칸과 notify 표지다(에셋 필드 값을 실행 노드로 옮긴다).
struct TestNodeHooks {
    void Record(StringView node, TestEventKind kind, int32 detail = 0) const noexcept {
        if (eventLog != nullptr) {
            eventLog->Record(node, kind, detail);
        }
    }

    const TestNodeControl* Find(StringView node) const noexcept {
        return control != nullptr ? control->Find(node) : nullptr;
    }

    bool Has(uint32 bit) const noexcept {
        return (notify & bit) != 0;
    }

    static int32 Milliseconds(float seconds) noexcept {
        return static_cast<int32>(seconds * TestMillisecondsPerSecond + 0.5f);
    }

    TestEventLog* eventLog = nullptr;
    TestControl* control = nullptr;
    uint32 notify = 0;
};

} // namespace rocks::ai_fixture
