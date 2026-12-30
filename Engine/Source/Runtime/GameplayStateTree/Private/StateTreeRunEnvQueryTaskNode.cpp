#include "GameplayStateTreeLog.h"

#include <Ai/Eqs/EnvQuery.generated.h>
#include <Ai/Eqs/EnvQuery.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryRequest.h>
#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Core/Text/NamePool.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <GameplayStateTree/Tasks/StateTreeRunEnvQueryTask.h>
#include <GameplayStateTree/Tasks/StateTreeRunEnvQueryTaskInstanceData.generated.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeTemplate.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// EQS 질의 task다(UE StateTreeRunEnvQueryTask.cpp — Docs/Design/StateTree 12.8절).
namespace rocks {

namespace {

using QueryData = StateTreeRunEnvQueryTaskInstanceData;

// 질의의 이름 있는 매개변수로 param의 값을 넣는다.
Result<void> SetParam(EnvQueryRequest& request, const AiDynamicParam& param) noexcept {
    const EnvQueryParamValue value = EnvQueryParamValue::FromFloat(param.value);
    switch (param.paramType) {
    case AiParamType::Int:
        return request.SetIntParam(param.paramName, value.AsInt());
    case AiParamType::Bool:
        return request.SetBoolParam(param.paramName, value.AsBool());
    case AiParamType::Float:
        break;
    }

    return request.SetFloatParam(param.paramName, param.value);
}

// 매개변수 이름의 글이다(로그). lease가 살아 있는 동안 유효하다.
StringView ParamName(StateTreeBuildContext& context, Name name, Result<NameLease>& lease) noexcept {
    NamePool* const names = context.Assets().Names();
    if (names != nullptr) {
        lease = names->Acquire(name);
    }

    return lease ? lease.Value().View() : StringView("unknown");
}

class RunEnvQueryRuntimeTask final : public StateTreeRuntimeTask {
public:
    explicit RunEnvQueryRuntimeTask(SharedPtr<const EnvQueryTemplate> query) noexcept
        : query_(Move(query)) {
        shouldCallTick_ = false;
        shouldCopyBoundPropertiesOnTick_ = false;
        shouldCopyBoundPropertiesOnExitState_ = false;
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<QueryData>(*this);
        // 질의가 없는 노드는 컴파일이 알렸다.
        if (!query_) {
            return StateTreeRunStatus::Failed;
        }

        EnvQueryRequest request(data.queryConfig.GetAllocator(), query_, data.queryOwner.Handle());
        for (const AiDynamicParam& param : data.queryConfig) {
            if (auto set = SetParam(request, param); !set) {
                Log::Error(LogGameplayStateTree,
                           "State Tree ({Asset}) node ({Node}) could not start its query: {Error}",
                           context.CurrentTemplate()->AssetName(), NodeName(),
                           ErrorCodeName(set.Error()));
                return StateTreeRunStatus::Failed;
            }
        }

        // 결과는 노드 콜백 밖(EQS manager의 Tick)에서 온다.
        data.queryId = request.Execute(
            StateTreeWorldAccess::Of(context).GetWorld(), data.runMode,
            EnvQueryFinishedDelegate::CreateLambda(
                [weak = context.MakeWeakExecutionContext()](
                    const SharedPtr<EnvQueryResult>& result) noexcept {
                    static_cast<void>(weak.Run([&](StateTreeExecutionContext& now) noexcept {
                        static_cast<const RunEnvQueryRuntimeTask*>(now.CurrentNode())
                            ->Finish(now, *result);
                    }));
                }));
        return data.queryId != EnvQueryInvalidId ? StateTreeRunStatus::Running
                                                 : StateTreeRunStatus::Failed;
    }

    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<QueryData>(*this);
        const int32 running = data.queryId;
        // 멈추면 결과 delegate가 바로 불린다. 먼저 비워 그 결과를 버린다.
        data.queryId = EnvQueryInvalidId;
        auto* manager =
            StateTreeWorldAccess::Of(context).GetWorld().GetSubsystem<EnvQueryManager>();
        if (running != EnvQueryInvalidId && manager != nullptr) {
            static_cast<void>(manager->AbortQuery(running));
        }
    }

private:
    void Finish(StateTreeExecutionContext& context, const EnvQueryResult& result) const noexcept {
        // 유지 전환으로 다시 들어온 뒤에 온 앞 질의의 결과는 버린다.
        auto* const data = context.InstanceDataAs<QueryData>(*this);
        if (data == nullptr || data->queryId != result.queryId) {
            return;
        }

        data->queryId = EnvQueryInvalidId;
        const bool found = result.IsSuccessful() && !result.items.IsEmpty();
        context.FinishTask(*this, found && WriteResult(context, *data, result)
                                      ? StateTreeFinishTaskType::Succeeded
                                      : StateTreeFinishTaskType::Failed);
    }

    // data.result가 가리키는 형식에 맞춰 쓴다. 쓰지 못하면 로그 뒤 거짓이다.
    bool WriteResult(StateTreeExecutionContext& context, const QueryData& data,
                     const EnvQueryResult& result) const noexcept {
        Result<void> written = WriteLocations(context, data, result);
        if (written.Error() == ErrorCode::TypeMismatch) {
            // 남은 형식은 Actor다.
            if (!result.itemType->IsChildOf(EnvQueryItemTypeActorBase::Get())) {
                Log::Warning(LogGameplayStateTree,
                             "State Tree ({Asset}) node ({Node}) wants actors but its query finds "
                             "locations",
                             context.CurrentTemplate()->AssetName(), NodeName());
                return false;
            }

            written = WriteActors(context, data, result);
        }

        if (!written) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) node ({Node}) could not write its query result: "
                       "{Error}",
                       context.CurrentTemplate()->AssetName(), NodeName(),
                       ErrorCodeName(written.Error()));
        }

        return written.IsOk();
    }

    static Result<void> WriteLocations(StateTreeExecutionContext& context, const QueryData& data,
                                       const EnvQueryResult& result) noexcept {
        World& world = StateTreeWorldAccess::Of(context).GetWorld();
        Result<void> one = data.result.TryWrite(context, result.ItemAsLocation(world, 0));
        if (one.Error() != ErrorCode::TypeMismatch) {
            return one;
        }

        Array<Vec3d> all(data.queryConfig.GetAllocator());
        if (auto listed = result.AllAsLocations(world, all); !listed) {
            return listed;
        }

        return data.result.TryWrite(context, all);
    }

    static Result<void> WriteActors(StateTreeExecutionContext& context, const QueryData& data,
                                    const EnvQueryResult& result) noexcept {
        Result<void> one =
            data.result.TryWrite(context, WeakObjectRef<Actor>(result.ItemAsActor(0)));
        if (one.Error() != ErrorCode::TypeMismatch) {
            return one;
        }

        Array<WeakObjectRef<Actor>> all(data.queryConfig.GetAllocator());
        for (usize index = 0; index < result.items.Size(); ++index) {
            if (auto added = all.TryPushBack(WeakObjectRef<Actor>(result.ItemAsActor(index)));
                !added) {
                return added;
            }
        }

        return data.result.TryWrite(context, all);
    }

    SharedPtr<const EnvQueryTemplate> query_;
};

} // namespace

StateTreeRunEnvQueryTaskInstanceData::StateTreeRunEnvQueryTaskInstanceData(
    Allocator& allocator) noexcept
    : result(StateTreePropertyRef::To<Vec3d, WeakObjectRef<Actor>, Array<Vec3d>,
                                      Array<WeakObjectRef<Actor>>>()),
      queryConfig(allocator) {
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeRunEnvQueryTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<StateTreeRuntimeNode>>;
    if (auto needed = StateTreeWorldAccess::Require(context); !needed) {
        return Created::Failure(needed.Error());
    }

    for (const AiDynamicParam& param : instance.queryConfig) {
        if (!param.blackboardKey.selectedKeyName.IsNone()) {
            auto lease = Result<NameLease>::Failure(ErrorCode::NotFound);
            Log::Warning(LogGameplayStateTree,
                         "State Tree ({Asset}) node ({Node}) query parameter {Param} has a "
                         "blackboard key; a State Tree uses its value",
                         context.TreeName(), context.NodeName(),
                         ParamName(context, param.paramName, lease));
        }
    }

    if (queryTemplate.Handle().IsNull()) {
        Log::Warning(LogGameplayStateTree, "State Tree ({Asset}) node ({Node}) has no query to run",
                     context.TreeName(), context.NodeName());
        return context.MakeNode<RunEnvQueryRuntimeTask>(SharedPtr<const EnvQueryTemplate>());
    }

    auto query = BuildEnvQueryTemplate(context.Assets(), context.Access(), queryTemplate.Handle(),
                                       context.NodeAllocator());
    if (!query) {
        return Created::Failure(query.Error());
    }

    return context.MakeNode<RunEnvQueryRuntimeTask>(Move(query.Value()));
}

StateTreeInstanceDefaults StateTreeRunEnvQueryTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
