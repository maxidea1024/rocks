#include "GameplayStateTreeLog.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <GameplayStateTree/Tasks/StateTreeDebugTextTask.h>
#include <GameplayStateTree/Tasks/StateTreeDebugTextTaskInstanceData.generated.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeTemplate.h>
#include <World/Debug/DebugDraw.h>
#include <World/World.h>

// 디버그 글자 task다(UE StateTreeDebugTextTask.cpp — Docs/Design/StateTree 12.12절).
namespace rocks {

namespace {

using DebugTextData = StateTreeDebugTextTaskInstanceData;

class DebugTextRuntimeTask final : public StateTreeRuntimeTask {
public:
    DebugTextRuntimeTask(String&& text, const Vec3d& offset, Color color, float fontScale) noexcept
        : text_(Move(text)), offset_(offset), color_(color), fontScale_(fontScale) {
        shouldCallTick_ = false;
        // 들어갈 때 쓴 enabled와 referenceActor로 나갈 때 지운다.
        shouldCopyBoundPropertiesOnTick_ = false;
        shouldCopyBoundPropertiesOnExitState_ = false;
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        const auto& data = *context.InstanceDataAs<DebugTextData>(*this);
        if (!data.enabled) {
            return StateTreeRunStatus::Running;
        }

        const StateTreeWorldAccess& access = StateTreeWorldAccess::Of(context);
        const ObjectHandle actor = data.referenceActor.Handle();
        if (!actor.IsNull() && access.Inspect(actor) != StateTreeObjectState::Alive) {
            Log::Warning(LogGameplayStateTree,
                         "State Tree ({Asset}) node ({Node}) shows no text; its reference actor is "
                         "gone",
                         context.CurrentTemplate()->AssetName(), NodeName());
            return StateTreeRunStatus::Running;
        }

        DebugTextOptions options;
        options.baseActor = actor;
        options.color = color_;
        options.drawShadow = true;
        options.fontScale = fontScale_;
        // 빈 글은 지우라는 뜻이므로 넣지 않는다.
        if (!text_.IsEmpty()) {
            DrawDebugString(access.GetWorld(), offset_, text_.View(), options);
        }

        if (!data.bindableText.IsEmpty()) {
            DrawDebugString(access.GetWorld(), offset_, data.bindableText.View(), options);
        }

        return StateTreeRunStatus::Running;
    }

    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult&) const noexcept override {
        const auto& data = *context.InstanceDataAs<DebugTextData>(*this);
        if (!data.enabled) {
            return;
        }

        DebugTextOptions options;
        options.baseActor = data.referenceActor.Handle();
        DrawDebugString(StateTreeWorldAccess::Of(context).GetWorld(), offset_, StringView(),
                        options);
    }

private:
    String text_;
    Vec3d offset_;
    Color color_;
    float fontScale_;
};

} // namespace

StateTreeDebugTextTask::StateTreeDebugTextTask(Allocator& allocator) noexcept
    : StateTreeTask(allocator), text(allocator), instance(allocator) {
    consideredForCompletion = false;
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeDebugTextTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<StateTreeRuntimeNode>>;
    if (auto needed = StateTreeWorldAccess::Require(context); !needed) {
        return Created::Failure(needed.Error());
    }

    const bool canShow = math::IsFinite(offset.x) && math::IsFinite(offset.y) &&
                         math::IsFinite(offset.z) && math::IsFinite(fontScale) && fontScale > 0.0f;
    if (!canShow) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree ({Asset}) node ({Node}) shows no text; it needs a finite offset "
                     "and a font scale above 0",
                     context.TreeName(), context.NodeName());
    }

    auto copied = text.TryClone(context.NodeAllocator());
    if (!copied) {
        return Created::Failure(copied.Error());
    }

    return context.MakeNode<DebugTextRuntimeTask>(Move(copied.Value()), offset, textColor,
                                                  fontScale);
}

StateTreeInstanceDefaults StateTreeDebugTextTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
