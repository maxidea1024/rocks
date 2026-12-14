#pragma once

#include <AiTestFixtures/TestNodeControl.h>
#include <Platform/Fatal.h>
#include <string.h>

namespace rocks::ai_fixture {

// 노드 이름별 조종 값 묶음이다(Docs/Design/AiRuntime 4.13절). 시험 노드는 ExecuteTask 등에서
// 자기 이름으로 찾는다.
//
// 사용 예: control.For("Wait").result = BtNodeResult::InProgress;
class TestControl {
public:
    static constexpr usize Capacity = 32;

    // node의 조종 값이다(없으면 기본값으로 만든다 — 가득 차거나 이름이 길면 Fatal: 시험 계약 위반).
    TestNodeControl& For(StringView node) noexcept {
        for (usize index = 0; index < count_; ++index) {
            if (entries_[index].NodeName() == node) {
                return entries_[index];
            }
        }

        if (count_ == Capacity || node.ByteCount() > TestEventLog::NameCapacity) {
            platform::Fatal("Test control is full or the node name is too long");
        }

        TestNodeControl& entry = entries_[count_++];
        memcpy(entry.name, node.Data(), node.ByteCount());
        entry.nameLength = node.ByteCount();
        return entry;
    }

    const TestNodeControl* Find(StringView node) const noexcept {
        for (usize index = 0; index < count_; ++index) {
            if (entries_[index].NodeName() == node) {
                return &entries_[index];
            }
        }

        return nullptr;
    }

private:
    TestNodeControl entries_[Capacity];
    usize count_ = 0;
};

} // namespace rocks::ai_fixture
