#pragma once

#include <AiTestFixtures/TestEventKind.h>
#include <Core/Text/StringView.h>
#include <string.h>

namespace rocks::ai_fixture {

// 시험 노드의 호출 기록이다(Docs/Design/AiRuntime 4.13절). 노드 이름·사건 종류·값을 고정 용량에
// 순서대로 남긴다. 넘치거나 이름이 길면 Overflowed()가 참이다(시험이 확인한다).
//
// 사용 예: CHECK(events.Describe(TestEventTask).View() == "A! A! B!");
class TestEventLog {
public:
    static constexpr usize Capacity = 512;
    static constexpr usize NameCapacity = 32;
    static constexpr usize TraceCapacity = 4096;

    struct Event {
        StringView Node() const noexcept {
            return StringView(node, nodeLength);
        }

        char node[NameCapacity]{};
        usize nodeLength = 0;
        TestEventKind kind = TestEventKind::Execute;
        int32 detail = 0;
    };

    // Describe 결과다(끝에 0이 있다 — 실패 기록에 그대로 쓴다).
    struct Trace {
        StringView View() const noexcept {
            return StringView(text, length);
        }

        const char* CString() const noexcept {
            return text;
        }

        char text[TraceCapacity]{};
        usize length = 0;
    };

    void Record(StringView node, TestEventKind kind, int32 detail = 0) noexcept {
        if (count_ == Capacity || node.ByteCount() > NameCapacity) {
            overflowed_ = true;
            return;
        }

        Event& event = events_[count_++];
        memcpy(event.node, node.Data(), node.ByteCount());
        event.nodeLength = node.ByteCount();
        event.kind = kind;
        event.detail = detail;
    }

    usize Count() const noexcept {
        return count_;
    }

    const Event& At(usize index) const noexcept {
        return events_[index];
    }

    usize CountOf(StringView node, TestEventKind kind) const noexcept {
        usize matches = 0;
        for (usize index = 0; index < count_; ++index) {
            if (events_[index].kind == kind && events_[index].Node() == node) {
                ++matches;
            }
        }

        return matches;
    }

    usize CountOf(TestEventKind kind) const noexcept {
        usize matches = 0;
        for (usize index = 0; index < count_; ++index) {
            if (events_[index].kind == kind) {
                ++matches;
            }
        }

        return matches;
    }

    // from부터 node·kind 사건의 첫 번호다(없으면 -1).
    int32 IndexOf(StringView node, TestEventKind kind, usize from = 0) const noexcept {
        for (usize index = from; index < count_; ++index) {
            if (events_[index].kind == kind && events_[index].Node() == node) {
                return static_cast<int32>(index);
            }
        }

        return -1;
    }

    // node·kind 사건의 마지막 detail이다(없으면 fallback).
    int32 LastDetail(StringView node, TestEventKind kind, int32 fallback = -1) const noexcept {
        for (usize index = count_; index > 0; --index) {
            if (events_[index - 1].kind == kind && events_[index - 1].Node() == node) {
                return events_[index - 1].detail;
            }
        }

        return fallback;
    }

    bool Overflowed() const noexcept {
        return overflowed_;
    }

    void Clear() noexcept {
        count_ = 0;
        overflowed_ = false;
    }

    // from부터 mask 종류 사건을 "이름기호"로 띄어 잇는다(예: "Root+ A! B?"). 넘치면 끝에 "..."다.
    Trace Describe(uint32 mask, usize from = 0) const noexcept {
        Trace trace;
        constexpr usize Reserve = 4;
        for (usize index = from; index < count_; ++index) {
            const Event& event = events_[index];
            if ((mask & TestEventBit(event.kind)) == 0) {
                continue;
            }

            const usize needed = (trace.length != 0 ? 1 : 0) + event.nodeLength + 1;
            if (trace.length + needed + Reserve >= TraceCapacity) {
                memcpy(trace.text + trace.length, "...", 3);
                trace.length += 3;
                break;
            }

            if (trace.length != 0) {
                trace.text[trace.length++] = ' ';
            }

            memcpy(trace.text + trace.length, event.node, event.nodeLength);
            trace.length += event.nodeLength;
            trace.text[trace.length++] = TestEventSymbols[static_cast<usize>(event.kind)];
        }

        trace.text[trace.length] = 0;
        return trace;
    }

private:
    Event events_[Capacity];
    usize count_ = 0;
    bool overflowed_ = false;
};

} // namespace rocks::ai_fixture
