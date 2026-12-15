// 질의 매개변수 요청 준비·실행이다(Docs/Design/AiRuntime 13.2–13.3절).
#include "../AiLog.h"
#include "../Blackboard/BlackboardKeyRules.h"
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/Eqs/AiDynamicParam.h>
#include <Ai/Eqs/EnvQuery.h>
#include <Ai/Eqs/EnvQueryParamValue.h>
#include <Ai/Eqs/EnvQueryParametrizedRequest.h>
#include <Ai/Eqs/EnvQueryPreparedRequest.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryRequest.h>
#include <World/World.h>
#include <Core/Text/String.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// 매개변수 형식이 받는 key 종류다(UE ConfigureBBKey의 filter와 같다).
bool EqsParamAcceptsKey(AiParamType type, BlackboardKeyKind kind) noexcept {
    switch (type) {
    case AiParamType::Float:
    case AiParamType::Int:
        return kind == BlackboardKeyKind::Float || kind == BlackboardKeyKind::Int;
    case AiParamType::Bool:
        return kind == BlackboardKeyKind::Bool;
    }

    return false;
}

// 선택자의 filter를 형식대로 다시 넣는다(13.2절).
Result<void> ConfigureEqsParamKey(BlackboardKeySelector& selector, AiParamType type) noexcept {
    selector.allowedTypes.Clear();
    selector.AllowNoneAsValue(true);
    switch (type) {
    case AiParamType::Float:
    case AiParamType::Int:
        if (auto added = selector.AddFloatFilter(); !added) {
            return added;
        }

        return selector.AddIntFilter();
    case AiParamType::Bool:
        return selector.AddBoolFilter();
    }

    return Result<void>::Success();
}

// 매개변수 이름 글자다(없으면 "unknown").
String EqsParamNameText(BtBuildContext& context, Name name) noexcept {
    String text(context.NodeAllocator());
    if (!blackboard::AppendNameText(context.Assets().Names(), name, text)) {
        text.Clear();
        (void)text.TryAppend("unknown");
    }

    return text;
}

// key 값을 key 종류의 형식 있는 값으로 읽는다.
EnvQueryParamValue ReadEqsParamKey(const BlackboardComponent& blackboard, BlackboardKey key,
                                   BlackboardKeyKind kind) noexcept {
    switch (kind) {
    case BlackboardKeyKind::Int:
        return EnvQueryParamValue::FromInt(blackboard.GetValueAsInt(key));
    case BlackboardKeyKind::Bool:
        return EnvQueryParamValue::FromBool(blackboard.GetValueAsBool(key));
    default:
        break;
    }

    return EnvQueryParamValue::FromFloat(blackboard.GetValueAsFloat(key));
}

// 질의 template 이름 pool에서 매개변수 이름 글자를 얻는다(로그).
StringView EqsPreparedParamName(const EnvQueryTemplate& query, Name name,
                                Result<NameLease>& lease) noexcept {
    NamePool* names = query.Names();
    lease =
        names != nullptr ? names->Acquire(name) : Result<NameLease>::Failure(ErrorCode::NotFound);
    return lease ? lease.Value().View() : StringView("unknown");
}

} // namespace

Result<void> AiDynamicParam::ConfigureBlackboardKey() noexcept {
    return ConfigureEqsParamKey(blackboardKey, paramType);
}

Result<EnvQueryPreparedRequest>
PrepareEnvQueryRequest(BtBuildContext& context,
                       const EnvQueryParametrizedRequest& request) noexcept {
    using Prepared = Result<EnvQueryPreparedRequest>;
    EnvQueryPreparedRequest prepared(context.NodeAllocator());
    prepared.runMode_ = request.runMode;
    const ObjectHandle query = request.queryTemplate.Handle();
    if (query.IsNull()) {
        // UE는 실행 때 INDEX_NONE이다 — 원인을 만들 때 남긴다.
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Tree}) node ({Node}) has no EQS query; it fails at run time",
                     context.TreeName(), context.NodeName());
        return Prepared::Success(Move(prepared));
    }

    auto made = context.AcquireEnvQueryTemplate(query);
    if (!made) {
        return Prepared::Failure(made.Error());
    }

    prepared.query_ = Move(made.Value());
    if (auto reserved = prepared.params_.TryReserve(request.queryConfig.Size()); !reserved) {
        return Prepared::Failure(reserved.Error());
    }

    for (const AiDynamicParam& source : request.queryConfig) {
        EnvQueryPreparedRequest::Param param;
        param.name = source.paramName;
        param.type = source.paramType;
        param.value = source.value;
        if (!source.blackboardKey.selectedKeyName.IsNone()) {
            if (!source.allowBlackboardKey) {
                // UE ensureMsgf — 편집기는 key 허용을 끌 때 이름을 비운다(13.2절).
                const String name = EqsParamNameText(context, source.paramName);
                Log::Warning(LogBehaviorTree,
                             "Behavior tree ({Tree}) node ({Node}): dynamic param {Param} doesn't "
                             "allow a blackboard key but has one; using its value",
                             context.TreeName(), context.NodeName(), name.View());
            } else {
                // filter는 저장되지 않는다 — 사본에 형식대로 넣은 뒤 푼다(13.2절).
                BlackboardKeySelector configured(context.NodeAllocator());
                if (auto copied = configured.TryCopyFrom(source.blackboardKey); !copied) {
                    return Prepared::Failure(copied.Error());
                }

                if (auto configuredKey = ConfigureEqsParamKey(configured, source.paramType);
                    !configuredKey) {
                    return Prepared::Failure(configuredKey.Error());
                }

                BlackboardKeySelector resolved(context.NodeAllocator());
                if (auto solved = context.ResolveKeySelector(configured, resolved); !solved) {
                    return Prepared::Failure(solved.Error());
                }

                if (resolved.IsSet() &&
                    EqsParamAcceptsKey(source.paramType, resolved.SelectedKeyKind())) {
                    param.key = resolved.SelectedKeyId();
                    param.keyKind = resolved.SelectedKeyKind();
                } else if (resolved.IsSet()) {
                    const String name = EqsParamNameText(context, source.paramName);
                    String key(context.NodeAllocator());
                    (void)blackboard::AppendNameText(context.Assets().Names(),
                                                     source.blackboardKey.selectedKeyName, key);
                    Log::Warning(LogBehaviorTree,
                                 "Behavior tree ({Tree}) node ({Node}): dynamic param {Param} "
                                 "can't read blackboard key {Key} of that type; using its value",
                                 context.TreeName(), context.NodeName(), name.View(), key.View());
                }
            }
        }

        if (auto kept = prepared.params_.TryPushBack(param); !kept) {
            return Prepared::Failure(kept.Error());
        }
    }

    return Prepared::Success(Move(prepared));
}

int32 EnvQueryPreparedRequest::Execute(World& world, ObjectHandle querier,
                                       const BlackboardComponent* blackboard,
                                       EnvQueryFinishedDelegate finished) const noexcept {
    if (!query_) {
        // 질의 없는 노드는 만들 때 Warning을 남겼다.
        return EnvQueryInvalidId;
    }

    // 실행 중 할당은 World(manager) 할당기다 — 묶음 할당기는 여러 World가 함께 쓴다.
    EnvQueryManager* manager = world.GetSubsystem<EnvQueryManager>();
    if (manager == nullptr) {
        Log::Warning(LogEqs, "Missing EQS manager!");
        return EnvQueryInvalidId;
    }

    EnvQueryRequest request(manager->GetAllocator(), query_, querier);
    for (const Param& param : params_) {
        EnvQueryParamValue value = EnvQueryParamValue::FromFloat(param.value);
        if (param.key != InvalidBlackboardKey && blackboard != nullptr) {
            value = ReadEqsParamKey(*blackboard, param.key, param.keyKind);
        } else if (param.key != InvalidBlackboardKey) {
            Result<NameLease> lease = Result<NameLease>::Failure(ErrorCode::NotFound);
            Log::Warning(LogEqs,
                         "Query [{Query}]: dynamic param {Param} has a blackboard key but no "
                         "blackboard was given; using its value",
                         query_->Name(), EqsPreparedParamName(*query_, param.name, lease));
        }

        Result<void> set = Result<void>::Success();
        switch (param.type) {
        case AiParamType::Float:
            set = request.SetFloatParam(param.name, value.AsFloat());
            break;
        case AiParamType::Int:
            set = request.SetIntParam(param.name, value.AsInt());
            break;
        case AiParamType::Bool:
            set = request.SetBoolParam(param.name, value.AsBool());
            break;
        }

        if (!set) {
            Log::Error(LogEqs, "Query [{Query}]: dynamic params can't be set: {Error}",
                       query_->Name(), ErrorCodeName(set.Error()));
            return EnvQueryInvalidId;
        }
    }

    return request.Execute(world, runMode_, Move(finished));
}

} // namespace rocks
