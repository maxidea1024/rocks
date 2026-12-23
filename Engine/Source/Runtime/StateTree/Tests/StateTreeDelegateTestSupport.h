#pragma once

#include "StateTreeEventTestSupport.h"

#include <StateTree/StateTreeDelegateDispatcher.h>
#include <StateTree/StateTreeDelegateListener.h>
#include <StateTreeTestFixtures/DelegateBadData.generated.h>
#include <StateTreeTestFixtures/DelegateBadData.h>
#include <StateTreeTestFixtures/DelegateData.generated.h>
#include <StateTreeTestFixtures/DelegateData.h>
#include <StateTreeTestFixtures/DelegateLinkData.generated.h>
#include <StateTreeTestFixtures/DelegateLinkData.h>
#include <StateTreeTestFixtures/DelegateUsageData.generated.h>
#include <StateTreeTestFixtures/DelegateUsageData.h>

// StateTree delegate 시험 공용 도움이다(Docs/Design/StateTree 9.12절, SR3c): DelegateData task를
// 만들고 listener를 dispatcher나 task의 끝남에 잇는다.
namespace rocks::state_tree_delegate_test {

using namespace state_tree_event_test;
using state_tree_fixture::DelegateBadData;
using state_tree_fixture::DelegateData;
using state_tree_fixture::DelegateLinkData;
using state_tree_fixture::DelegateUsageData;

inline constexpr float Step = 0.25f;
inline constexpr usize TraceBytes = 256;

// 콜백이 불린 순서다(콜백마다 글자 하나).
class Trace {
public:
    void Add(char mark) noexcept {
        if (size_ < TraceBytes) {
            text_[size_] = mark;
            ++size_;
        }
    }

    void Clear() noexcept {
        size_ = 0;
    }

    // 다르면 실제 글을 시험 실패로 남긴다(부른 CHECK도 자기 줄을 남긴다).
    bool Is(StringView expected) const noexcept {
        const StringView actual(text_, size_);
        if (actual == expected) {
            return true;
        }

        char message[TraceBytes + 32];
        FixedStringBuilder text{Span<char>(message, sizeof(message) - 1)};
        text.Append("trace: ").Append(actual);
        message[text.View().ByteCount()] = 0;
        test::RecordFailure(message, __FILE__, __LINE__);
        return false;
    }

private:
    char text_[TraceBytes]{};
    usize size_ = 0;
};

// StateTreeTransition::delegateListener의 필드 id다.
inline Guid TransitionListenerField() noexcept {
    for (const FieldSchema& field : GeneratedType<StateTreeTransition>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView("delegateListener")) {
            return field.id;
        }
    }

    platform::Fatal("StateTreeTransition has no delegate listener");
}

// task의 최상위 DelegateData 멤버다.
inline DelegateData& DelegatesOf(StateTreeExecutionContext& context,
                                 const StateTreeRuntimeNode& node) noexcept {
    DelegateData* data = context.InstanceDataAs<DelegateData>(node);
    if (data == nullptr) {
        platform::Fatal("Test node has no delegate data");
    }

    return *data;
}

// DelegateData task로 짓는 probe 장면이다. values는 모든 DelegateData task의 기본값이다.
struct DelegateScene : EventScene {
    DelegateScene() noexcept : values(scene.env.allocator) {
    }

    // state(비면 전역 task)에 DelegateData task를 더하고 그 id를 준다.
    Guid Add(ObjectHandle state, StringView name,
             PropertyRefCallback* callback = nullptr) noexcept {
        return AddRefTask(*this, state, name, values, callback);
    }

    StateTreeBindingSegment Field(StringView name, int32 index = StateTreeBindingNoIndex) noexcept {
        return FieldSegment<DelegateData>(*this, name, index);
    }

    StateTreeBindingSegment LinkField(StringView name) noexcept {
        return FieldSegment<DelegateLinkData>(*this, name);
    }

    // source의 dispatcher 멤버 → target의 listener 멤버다.
    bool Listen(const Guid& source, StringView dispatcher, const Guid& target,
                StringView listener = "listener") noexcept {
        const StateTreeBindingSegment from[] = {Field(dispatcher)};
        const StateTreeBindingSegment to[] = {Field(listener)};
        return BindPath(*this, source, Segments(from), target, Segments(to));
    }

    // task source의 끝남 → target의 listener 멤버다.
    bool ListenCompletion(const Guid& source, StateTreeTaskCompletionCondition completion,
                          const Guid& target, StringView listener = "listener") noexcept {
        const StateTreeBindingSegment to[] = {Field(listener)};
        return BindPath(*this, source, Segments(), target, Segments(to)) &&
               SetCompletion(completion);
    }

    // from에서 to로 가는 OnDelegate 전환이다. 아직 잇지 않았다.
    ObjectHandle OnDelegate(ObjectHandle from, ObjectHandle to) noexcept {
        return Goto(from, StateTreeTransitionTrigger::OnDelegate, to);
    }

    // 전환의 listener를 source의 dispatcher 멤버에 잇는다.
    bool Hear(ObjectHandle transition, const Guid& source, StringView dispatcher) noexcept {
        const StateTreeBindingSegment from[] = {Field(dispatcher)};
        return HearPath(transition, source, Segments(from));
    }

    bool HearCompletion(ObjectHandle transition, const Guid& source,
                        StateTreeTaskCompletionCondition completion) noexcept {
        return HearPath(transition, source, Segments()) && SetCompletion(completion);
    }

    bool HearPath(ObjectHandle transition, const Guid& source, Segments from) noexcept {
        const StateTreeBindingSegment to[] = {
            state_tree_binding_test::Segment(TransitionListenerField())};
        return !transition.IsNull() &&
               BindPath(*this, source, from, TransitionId(*this, transition), Segments(to));
    }

    // 마지막 binding을 끝남 binding으로 바꾼다.
    bool SetCompletion(StateTreeTaskCompletionCondition completion) noexcept {
        Get<StateTree>(tree)->bindings.Last().completion = completion;
        return true;
    }

    void ClearBindings() noexcept {
        Get<StateTree>(tree)->bindings.Clear();
    }

    DelegateData values;
};

// 시작해 둔 실행 하나다.
struct DelegateRun : ExecRun {
    explicit DelegateRun(EventScene& exec) noexcept
        : ExecRun(exec.Build(), exec.scene.env.allocator, &exec.names.dictionary) {
        started = ready && context.Start() == StateTreeRunStatus::Running;
    }

    // Tick한 뒤에도 돌고 활성 경로가 path인지다.
    bool Ticks(StringView path) noexcept {
        return context.Tick(Step) == StateTreeRunStatus::Running && ActiveIs(path);
    }

    bool Stops() noexcept {
        return context.Stop() == StateTreeRunStatus::Stopped;
    }

    bool started = false;
};

} // namespace rocks::state_tree_delegate_test
