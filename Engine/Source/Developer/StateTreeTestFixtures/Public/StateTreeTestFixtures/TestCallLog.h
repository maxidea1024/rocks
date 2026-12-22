#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks::state_tree_fixture {

// 시험 노드 콜백 종류다.
enum class TestCall : uint8 {
    EnterState,
    ExitState,
    StateCompleted,
    Tick,
    TriggerTransitions,
    TreeStart,
    TreeStop,
    TestCondition,
    // 콜백 안에서 다시 부른 Start·Tick(status = 그 결과).
    ReentrantStart,
    ReentrantTick,
    Score,
    // property function 계산(value = result).
    Execute
};

// 콜백 기록 하나다.
struct TestCallRecord {
    static constexpr usize NameBytes = 32;

    char node[NameBytes]{};
    TestCall call = TestCall::EnterState;
    StateTreeStateChangeType changeType = StateTreeStateChangeType::None;
    // 콜백 중인 상태(전환의 currentState)다.
    StateTreeStateHandle state;
    // 전환 currentRunStatus 또는 상태 완료 결과다.
    StateTreeRunStatus status = StateTreeRunStatus::Unset;
    // 콜백 때의 instance 값이다.
    int32 value = 0;
    // 들어가기·나가기 전환의 targetState다(그 밖 콜백은 무효).
    StateTreeStateHandle target;

    bool Is(StringView name, TestCall kind) const noexcept {
        return call == kind && StringView(node) == name;
    }
};

// 시험 노드 콜백 기록부다(리플렉션 없는 C++ — Docs/Design/StateTree 4.14절). 노드가 쓰고 시험이
// 순서·횟수를 본다. MaxRecords를 넘는 기록은 버리고 Overflowed가 참이 된다.
class TestCallLog {
public:
    static constexpr uint32 MaxRecords = 256;
    static constexpr int32 NotFound = -1;

    void Add(StringView node, TestCall call, StateTreeStateChangeType changeType,
             StateTreeStateHandle state, StateTreeRunStatus status, int32 value,
             StateTreeStateHandle target = StateTreeStateHandle{}) noexcept {
        if (count_ == MaxRecords) {
            overflowed_ = true;
            return;
        }

        TestCallRecord& record = records_[count_];
        record = TestCallRecord{};
        const usize bytes = node.ByteCount() < TestCallRecord::NameBytes - 1
                                ? node.ByteCount()
                                : TestCallRecord::NameBytes - 1;
        for (usize index = 0; index < bytes; ++index) {
            record.node[index] = node.Data()[index];
        }

        record.call = call;
        record.changeType = changeType;
        record.state = state;
        record.status = status;
        record.value = value;
        record.target = target;
        ++count_;
    }

    uint32 Size() const noexcept {
        return count_;
    }

    const TestCallRecord& operator[](uint32 index) const noexcept {
        if (index >= count_) {
            platform::Fatal("TestCallLog index is out of range");
        }

        return records_[index];
    }

    uint32 Count(StringView node, TestCall call) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count_; ++index) {
            if (records_[index].Is(node, call)) {
                ++matches;
            }
        }

        return matches;
    }

    // call 종류 기록 수다(노드 무관).
    uint32 CountCalls(TestCall call) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count_; ++index) {
            if (records_[index].call == call) {
                ++matches;
            }
        }

        return matches;
    }

    // nth(0부터)번째 node·call 기록 번호다(없으면 NotFound).
    int32 IndexOf(StringView node, TestCall call, uint32 nth = 0) const noexcept {
        for (uint32 index = 0; index < count_; ++index) {
            if (records_[index].Is(node, call)) {
                if (nth == 0) {
                    return static_cast<int32>(index);
                }

                --nth;
            }
        }

        return NotFound;
    }

    // nth번째 기록이다(없으면 Fatal).
    const TestCallRecord& Find(StringView node, TestCall call, uint32 nth = 0) const noexcept {
        const int32 index = IndexOf(node, call, nth);
        if (index == NotFound) {
            platform::Fatal("TestCallLog record not found");
        }

        return records_[index];
    }

    bool Overflowed() const noexcept {
        return overflowed_;
    }

    void Clear() noexcept {
        count_ = 0;
        overflowed_ = false;
    }

    // 앞 size개만 남긴다(예: 시험 끝 Stop의 기록을 버림). size가 지금 수보다 크면 Fatal이다.
    void Truncate(uint32 size) noexcept {
        if (size > count_) {
            platform::Fatal("TestCallLog truncate size is larger than the record count");
        }

        count_ = size;
    }

private:
    TestCallRecord records_[MaxRecords]{};
    uint32 count_ = 0;
    bool overflowed_ = false;
};

} // namespace rocks::state_tree_fixture
