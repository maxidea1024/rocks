#include "StateTreeExecutionCore.h"
#include "StateTreeParallelRun.h"
#include "../StateTreeLog.h"
#include "../StateTreeParameterOverrides.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>

// 나란히 도는 tree다(UE StateTreeRunParallelStateTreeTask.cpp — Docs/Design/StateTree 11.17절).
namespace rocks {

namespace {

// 부모의 난수에서 자식의 seed를 뽑는다(SRD108).
uint64 StateTreeDrawSeed(RandomStream& random) noexcept {
    constexpr uint32 HalfBits = 32;
    const uint64 high = random.NextUInt32();
    return (high << HalfBits) | random.NextUInt32();
}

} // namespace

StateTreeRunStatus StateTreeParallelRun::Start(StateTreeExecutionContext& parent,
                                               const Request& request,
                                               SharedPtr<StateTreeParallelRun>& out) noexcept {
    SharedPtr<const StateTreeTemplate> templ;
    StateTreeLinkedOverrideEntry* item = nullptr;
    if (!FindTemplate(parent, request, templ, item)) {
        return StateTreeRunStatus::Failed;
    }

    Allocator& allocator = parent.InstanceData().allocator_;
    auto made = SharedPtr<StateTreeParallelRun>::TryMake(allocator, allocator);
    if (!made) {
        ReportFailure(parent, request, *templ, made.Error());
        return StateTreeRunStatus::Failed;
    }

    StateTreeParallelRun& run = *made.Value();
    if (!run.Open(parent, request, templ)) {
        return StateTreeRunStatus::Failed;
    }

    StateTreeRunStatus status = StateTreeRunStatus::Failed;
    if (item != nullptr) {
        if (auto built = parent.InstanceData().Root().BuildOverrideParameters(*item, templ);
            !built) {
            ReportFailure(parent, request, *templ, built.Error());
            return StateTreeRunStatus::Failed;
        }

        run.overridden_ = true;
        // 시작이 노드를 부르기 전에 사본을 만든다. 노드가 표를 바꿔도 된다.
        status = run.Begin(parent, request, item->parameters);
    } else {
        Array<Guid> skipped(allocator);
        auto parameters = StateTreeParameterOverrides::Merge(
            request.parameters, templ->DefaultParameters(), skipped, allocator);
        if (!parameters) {
            ReportFailure(parent, request, *templ, parameters.Error());
            return StateTreeRunStatus::Failed;
        }

        for (const Guid& id : skipped) {
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) node ({Node}) parameter {Id} does not match "
                         "parallel tree '{Target}'. The default value is used",
                         parent.CurrentTemplate()->AssetName(), request.nodeName, id,
                         templ->AssetName());
        }

        status = run.Begin(parent, request, parameters.Value());
    }

    if (status == StateTreeRunStatus::Running) {
        out = Move(made.Value());
    }

    return status;
}

bool StateTreeParallelRun::FindTemplate(StateTreeExecutionContext& parent, const Request& request,
                                        SharedPtr<const StateTreeTemplate>& templ,
                                        StateTreeLinkedOverrideEntry*& item) noexcept {
    StateTreeInstanceData& root = parent.InstanceData().Root();
    const StringView assetName = parent.CurrentTemplate()->AssetName();
    if (!root.FindLinkedOverride(request.overrideTag, parent.Tags(), assetName, item)) {
        return false;
    }

    const ObjectHandle asset = item != nullptr ? item->asset : request.asset;
    if (asset.IsNull()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) can't run a parallel tree: no state tree is "
                   "set",
                   assetName, request.nodeName);
        return false;
    }

    const SharedPtr<const StateTreeTemplate>* const found = root.FindLinkedTemplate(asset);
    if (found == nullptr) {
        if (root.ReportMissingTemplate(asset)) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) node ({Node}) can't run its parallel tree: no "
                       "template was added for it",
                       assetName, request.nodeName);
        }

        return false;
    }

    templ = *found;
    return true;
}

void StateTreeParallelRun::ReportFailure(const StateTreeExecutionContext& parent,
                                         const Request& request, const StateTreeTemplate& templ,
                                         ErrorCode code) noexcept {
    Log::Error(LogStateTree,
               "State Tree ({Asset}) node ({Node}) can't run parallel tree '{Target}': {Code}",
               parent.CurrentTemplate()->AssetName(), request.nodeName, templ.AssetName(),
               ErrorCodeName(code));
}

bool StateTreeParallelRun::Open(const StateTreeExecutionContext& parent, const Request& request,
                                const SharedPtr<const StateTreeTemplate>& templ) noexcept {
    if (auto opened = data_.Initialize(templ, parent); !opened) {
        ReportFailure(parent, request, *templ, opened.Error());
        return false;
    }

    // 서로를 나란히 부르는 에셋은 끝없이 새 실행을 만든다(SRD107).
    if (data_.IsHostedBy(templ->Asset())) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) can't run parallel tree '{Target}': it is "
                   "already running",
                   parent.CurrentTemplate()->AssetName(), request.nodeName, templ->AssetName());
        return false;
    }

    if (!StateTreeExecutionCore::SharesContextData(*parent.Template(), *templ)) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) can't run parallel tree '{Target}': it does "
                   "not have a compatible schema",
                   parent.CurrentTemplate()->AssetName(), request.nodeName, templ->AssetName());
        return false;
    }

    return true;
}

StateTreeRunStatus StateTreeParallelRun::Begin(StateTreeExecutionContext& parent,
                                               const Request& request,
                                               const PropertyBag& parameters) noexcept {
    StateTreeStartParameters start;
    start.globalParameters = &parameters;
    start.randomSeed = StateTreeDrawSeed(parent.Random());
    StateTreeExecutionContext context(parent, data_);
    const StateTreeRunStatus status = context.Start(start);
    if (status != StateTreeRunStatus::Running) {
        return status;
    }

    auto added = parent.AddScheduledTickRequest(context.NextScheduledTick());
    if (!added) {
        ReportFailure(parent, request, *data_.Template(), added.Error());
        static_cast<void>(context.Stop());
        return StateTreeRunStatus::Failed;
    }

    request_ = added.Value();
    owner_ = parent.MakeWeakExecutionContext();
    data_.SetTickScheduler(this);
    return status;
}

bool StateTreeParallelRun::UpdateParameters(const StateTreeExecutionContext& parent,
                                            const PropertyBag& values,
                                            StringView nodeName) noexcept {
    if (overridden_) {
        return true;
    }

    // 맞지 않는 id는 시작할 때 알렸다.
    auto moved = data_.globalParameters_.CopyMatchingValuesById(values);
    if (!moved) {
        Log::Error(
            LogStateTree,
            "State Tree ({Asset}) node ({Node}) can't update the parameters of parallel tree "
            "'{Target}': {Code}",
            parent.CurrentTemplate()->AssetName(), nodeName, data_.Template()->AssetName(),
            ErrorCodeName(moved.Error()));
    }

    return moved.IsOk();
}

StateTreeRunStatus StateTreeParallelRun::Tick(StateTreeExecutionContext& parent,
                                              float deltaTime) noexcept {
    StateTreeExecutionContext context(parent, data_);
    const StateTreeRunStatus status = context.TickUpdateTasks(deltaTime);
    static_cast<void>(parent.UpdateScheduledTickRequest(request_, context.NextScheduledTick()));
    return status;
}

void StateTreeParallelRun::TriggerTransitions(StateTreeExecutionContext& parent,
                                              const StateTreeRuntimeTask& task) noexcept {
    StateTreeExecutionContext context(parent, data_);
    // 이미 끝났으면 task도 그 결과로 끝나 있다.
    if (context.RunStatus() != StateTreeRunStatus::Running) {
        return;
    }

    const StateTreeRunStatus status = context.TickTriggerTransitions();
    static_cast<void>(parent.UpdateScheduledTickRequest(request_, context.NextScheduledTick()));
    if (status != StateTreeRunStatus::Running) {
        parent.FinishTask(task, status == StateTreeRunStatus::Succeeded
                                    ? StateTreeFinishTaskType::Succeeded
                                    : StateTreeFinishTaskType::Failed);
    }
}

void StateTreeParallelRun::Stop(StateTreeExecutionContext& parent, StringView nodeName) noexcept {
    static_cast<void>(parent.RemoveScheduledTickRequest(request_));
    StateTreeExecutionContext context(parent, data_);
    static_cast<void>(context.Stop());
    // 외부 data 등 나가기에 쓰는 것이 없으면 멈추지 못한다. 까닭은 그쪽이 알렸다.
    if (context.RunStatus() == StateTreeRunStatus::Running) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) can't stop parallel tree '{Target}'. It is "
                   "removed without exiting its states",
                   parent.CurrentTemplate()->AssetName(), nodeName, data_.Template()->AssetName());
    }
}

void StateTreeParallelRun::ScheduleNextTick(StateTreeTickReason) noexcept {
    // 까닭은 다음 tick 때에 들어 있다.
    const StateTreeExecutionContext context(data_);
    static_cast<void>(owner_.UpdateScheduledTickRequest(request_, context.NextScheduledTick()));
}

} // namespace rocks
