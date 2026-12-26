#pragma once

#include <Ai/BehaviorTree/Debugger/BehaviorTreeStep.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// component 하나의 기록이다(UE UBehaviorTreeComponent::DebuggerSteps — Docs/Design/AiRuntime
// 17.3절). BehaviorTreeRecorder가 만든다. 트리를 다시 시작하면 앞의 단계는 없다.
class ROCKS_BEHAVIORTREEDEBUG_API BehaviorTreeTimeline {
public:
    BehaviorTreeTimeline(ObjectHandle component, Allocator& allocator) noexcept;

    // BehaviorTreeComponent다. World가 끝난 뒤에도 값은 그대로다.
    ObjectHandle Component() const noexcept {
        return component_;
    }

    // component를 가진 Actor와 그 이름이다("Guard#12").
    ObjectHandle Owner() const noexcept {
        return owner_;
    }

    StringView OwnerName() const noexcept {
        return ownerName_.View();
    }

    // 번호 순이다. 비어 있지 않다. 번호가 이어지지 않을 수 있다(BehaviorTreeStep::number).
    Span<const SharedPtr<const BehaviorTreeStep>> Steps() const noexcept {
        return steps_.View();
    }

    // number번 단계의 자리다. 없으면 비었다.
    Optional<usize> Find(uint64 number) const noexcept;
    // World 시각 seconds보다 늦지 않은 마지막 단계의 자리다. 첫 단계보다 앞이면 비었다.
    Optional<usize> FindAt(double seconds) const noexcept;

private:
    friend class BehaviorTreeRecorder;

    // 앞에서부터 버려 limit개 이하로 만든다.
    void Trim(usize limit) noexcept;

    ObjectHandle component_;
    ObjectHandle owner_;
    String ownerName_;
    Array<SharedPtr<const BehaviorTreeStep>> steps_;
};

} // namespace rocks
