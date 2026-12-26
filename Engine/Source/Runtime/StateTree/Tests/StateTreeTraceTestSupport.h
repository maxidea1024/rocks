#pragma once

#include "StateTreeDebugTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <StateTree/Debugger/StateTreeTraceLayout.h>
#include <StateTree/Debugger/StateTreeTraceRecorder.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>
#include <StateTreeDebug/StateTreeRecording.h>
#include <TraceAnalysis/TraceStreamDecoder.h>
#include <TraceCapture/Tests/TraceCaptureTestSupport.h>
#include <TraceCapture/TraceSession.h>

// trace 기록과 분석 시험의 공용 도움이다(Docs/Design/StateTree 14.9절, SR8b).
namespace rocks::state_tree_trace_test {

using namespace state_tree_run_parallel_test;
using namespace state_tree_debug_test;

// 스스로 비우는 writer로 기억에 쓰는 trace 세션이다. 소멸하면 멈춘다.
struct TraceRun {
    // definitionBytes가 0이면 정의 버퍼는 기본 크기다.
    explicit TraceRun(Allocator& allocator, bool enabled = true, bool values = false,
                      usize definitionBytes = 0) noexcept
        : output(allocator) {
        TraceSessionSettings settings;
        settings.allocator = &allocator;
        settings.writerMode = TraceWriterMode::Manual;
        if (definitionBytes != 0) {
            settings.definitionBufferBytes = definitionBytes;
        }

        ready = session.Start(settings).IsOk() && RegisterStateTreeTraceTypes(session).IsOk() &&
                session.AttachCallbackOutput(&tracetest::MemoryOutput::Write, &output).IsOk() &&
                Enable(StateTreeTraceLayout::ChannelName, enabled) &&
                Enable(StateTreeTraceLayout::DataChannelName, values);
    }

    ~TraceRun() {
        Stop();
    }

    bool Enable(StringView channel, bool on) noexcept {
        return session.SetChannelEnabled(channel, on).IsOk();
    }

    void Stop() noexcept {
        if (session.IsRunning()) {
            CHECK(UnregisterStateTreeTraceTypes(session));
            session.Stop();
        }
    }

    // 멈추고 쓴 것을 out에 읽는다.
    bool Read(Allocator& allocator, StateTreeRecording& out) noexcept {
        Stop();
        TraceStreamDecoder decoder(allocator);
        return decoder.Decode(output.bytes.View()) && out.Read(decoder).IsOk();
    }

    tracetest::MemoryOutput output;
    TraceSession session;
    bool ready = false;
};

// 정한 주인을 대신하는 객체 접근이다.
class TraceOwner final : public StateTreeObjectAccess {
public:
    TraceOwner(ObjectRegistry& registry, const ObjectAccessContext& access,
               ObjectHandle owner) noexcept
        : StateTreeObjectAccess(registry, access), owner_(owner) {
    }

    ObjectHandle Owner() const noexcept override {
        return owner_;
    }

private:
    ObjectHandle owner_;
};

// 받은 사건을 둘에게 차례로 넘긴다.
class EventFork final : public StateTreeDebugObserver {
public:
    EventFork(StateTreeDebugObserver& first, StateTreeDebugObserver& second) noexcept
        : first_(first), second_(second) {
    }

    void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept override {
        first_.OnStateTreeEvent(event);
        second_.OnStateTreeEvent(event);
    }

private:
    StateTreeDebugObserver& first_;
    StateTreeDebugObserver& second_;
};

// path가 name("Root.A" — 빈 글은 없음)인지다.
inline bool PathIs(const StateTreeRecording& recording, Span<const StateTreeRecordedState> path,
                   StringView name) noexcept {
    SystemAllocator allocator;
    StringBuilder<128> text(allocator);
    for (usize index = 0; index < path.Size(); ++index) {
        text.Append(index != 0 ? "." : "");
        text.Append(recording.StateName(path[index].asset, path[index].state));
    }

    return text.View() == name;
}

// Root[RT]{A[AT], B[BT]}다. A는 매 Tick B로 간다.
struct TraceTree : ExecScene {
    TraceTree() noexcept : ExecScene(1) {
        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        ready = scene.registered && !Task(root, "RT").IsNull() && !Task(a, "AT").IsNull() &&
                !Task(b, "BT").IsNull() && !Goto(a, StateTreeTransitionTrigger::OnTick, b).IsNull();
    }

    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    bool ready = false;
};

} // namespace rocks::state_tree_trace_test
