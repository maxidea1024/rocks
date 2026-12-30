// EQS를 돌리는 behavior tree 노드다(UE UBTService_RunEQS·UBTTask_RunEQSQuery — Docs/Design/
// AiRuntime 13.7·13.8절).
#include "../AiLog.h"
#include "BtNodeText.h"
#include "Services/BtRuntimeRunEqsService.h"
#include "Tasks/BtRuntimeRunEqsQuery.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Runtime/BtInstance.h>
#include <Ai/BehaviorTree/Services/BtServiceRunEqs.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunEqsQuery.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Eqs/Items/EnvQueryItemType.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Ai/AiMessage.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 실행 값 설명(`request: {id}`)의 글자 상한이다.
constexpr usize BtEqsRequestTextBytes = 32;

// 질의 주인이다(UE: owner가 Controller면 그 Pawn, 아니면 owner — Pawn이 없으면 null).
ObjectHandle EqsNodeQuerier(BehaviorTreeComponent& owner) noexcept {
    const ObjectHandle actor = owner.GetOwner();
    auto pawn = owner.GetWorld().With<Controller>(
        actor, [](Controller& controller) noexcept { return controller.PawnHandle(); });
    return pawn ? pawn.Value() : actor;
}

// blackboard를 빌려 요청을 낸다(없으면 blackboard 없이 — 매개변수 key는 Warning 뒤 값).
int32 ExecuteEqsNodeRequest(BehaviorTreeComponent& owner, const EnvQueryPreparedRequest& request,
                            ObjectHandle querier, EnvQueryFinishedDelegate finished) noexcept {
    World& world = owner.GetWorld();
    int32 id = EnvQueryInvalidId;
    auto ran = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        id = request.Execute(world, querier, &blackboard, Move(finished));
    });
    if (!ran) {
        id = request.Execute(world, querier, nullptr, Move(finished));
    }

    return id;
}

// 결과 0번 item을 key에 쓰거나 실패면 지운다(UE OnQueryFinished의 저장 몫). 저장까지 됐으면 참.
bool StoreEqsNodeResult(BehaviorTreeComponent& owner, const BtRuntimeNode& node,
                        const EnvQueryResult& result, BlackboardKey key, bool updateOnFail,
                        StringView keyName) noexcept {
    World& world = owner.GetWorld();
    const bool found =
        result.IsSuccessful() && !result.items.IsEmpty() && result.itemType != nullptr;
    if (!found && !updateOnFail) {
        return false;
    }

    bool stored = false;
    auto borrowed = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        if (!found) {
            if (key != InvalidBlackboardKey) {
                blackboard.ClearValue(key);
            }

            return;
        }

        stored =
            key != InvalidBlackboardKey &&
            result.itemType->StoreInBlackboard(world, blackboard, key, result.ItemRawMemory(0));
        if (!stored) {
            Log::Warning(LogBehaviorTree, "Failed to store query result! item:{Item} key:{Key}",
                         result.itemType->Name(), keyName);
        }
    });
    if (!borrowed) {
        // UE check(MyBlackboard).
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) node ({Node}): no blackboard to store query result",
                     node.OwnerTemplate().AssetName(), node.NodeName());
    }

    return stored;
}

// 실행 노드에 넘길 key 선택자·이름·설명이다.
struct EqsNodeKey {
    BlackboardKey key = InvalidBlackboardKey;
    String name;
    String description;
};

// key를 풀고 설명을 만든다(UE GetStaticDescription — "{기반}: {질의}\nResult Blackboard key:
// {key}"의 뒤쪽, 기반은 실행 노드가 붙인다).
Result<EqsNodeKey> PrepareEqsNodeKey(BtBuildContext& context, const BlackboardKeySelector& selector,
                                     const EnvQueryPreparedRequest& request) noexcept {
    using Prepared = Result<EqsNodeKey>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    if (auto solved = context.ResolveKeySelector(selector, resolved); !solved) {
        return Prepared::Failure(solved.Error());
    }

    EqsNodeKey made{InvalidBlackboardKey, String(context.NodeAllocator()),
                    String(context.NodeAllocator())};
    made.key = resolved.SelectedKeyId();
    if (auto named = bt_text::AppendSelectorName(context, resolved, made.name); !named) {
        return Prepared::Failure(named.Error());
    }

    auto described = made.description.TryAppend(": ");
    if (described) {
        described = made.description.TryAppend(request.Query() ? request.Query()->Name()
                                                               : StringView("None"));
    }

    if (described) {
        described = made.description.TryAppend("\nResult Blackboard key: ");
    }

    if (described) {
        described = made.description.TryAppend(made.name.View());
    }

    if (!described) {
        return Prepared::Failure(described.Error());
    }

    return Prepared::Success(Move(made));
}

// 질의 끝 메시지 이름이다(World 이름 pool).
Result<Name> EqsQueryFinishedName(World& world) noexcept {
    NamePool* names = world.Objects().Names();
    return names != nullptr ? names->TryIntern(AiMessageNames::QueryFinished)
                            : Result<Name>::Failure(ErrorCode::NotReady);
}

// memory를 담은 instance의 묶음이다(delegate가 쥔다 — 노드 수명). 못 찾으면 계약 위반 Error 뒤
// null이다.
SharedPtr<const BehaviorTreeTemplateSet> EqsNodeTemplates(BehaviorTreeComponent& owner,
                                                          const BtRuntimeNode& node,
                                                          const uint8* memory) noexcept {
    const int32 instance = owner.FindInstanceOwningMemory(memory);
    SharedPtr<const BehaviorTreeTemplateSet> templates = owner.InstanceTemplates(instance);
    if (!templates) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) node ({Node}) can't find the instance of its memory; "
                   "the query is not started",
                   node.OwnerTemplate().AssetName(), node.NodeName());
    }

    return templates;
}

// World의 질의를 중단한다(manager가 없으면 할 일 없음).
void AbortEqsNodeQuery(World& world, int32 queryId) noexcept {
    if (queryId == EnvQueryInvalidId) {
        return;
    }

    if (auto* manager = world.GetSubsystem<EnvQueryManager>()) {
        (void)manager->AbortQuery(queryId);
    }
}

} // namespace

// --- service ---

BtServiceRunEqs::BtServiceRunEqs(Allocator& allocator) noexcept
    : BtServiceBlackboardBase(allocator), eqsRequest(allocator) {
    (void)nodeName.TryAssign("Run EQS query on a regular basis");
    // UE: Actor·Vector만 받는다.
    (void)blackboardKey.AddObjectFilter(TypeIdOf<Actor>());
    (void)blackboardKey.AddVectorFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtServiceRunEqs::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    auto request = PrepareEnvQueryRequest(context, eqsRequest);
    if (!request) {
        return Created::Failure(request.Error());
    }

    auto key = PrepareEqsNodeKey(context, blackboardKey, request.Value());
    if (!key) {
        return Created::Failure(key.Error());
    }

    return context.MakeNode<BtRuntimeRunEqsService>(Move(request.Value()), key.Value().key,
                                                    updateBlackboardOnFail, Move(key.Value().name),
                                                    Move(key.Value().description));
}

BtRuntimeRunEqsService::BtRuntimeRunEqsService(EnvQueryPreparedRequest request, BlackboardKey key,
                                               bool updateOnFail, String keyName,
                                               String description) noexcept
    : request_(Move(request)), key_(key), updateOnFail_(updateOnFail), keyName_(Move(keyName)),
      description_(Move(description)) {
    // UE: bNotifyBecomeRelevant = false·bNotifyCeaseRelevant = true.
    notifyBecomeRelevant_ = false;
    notifyCeaseRelevant_ = true;
}

void BtRuntimeRunEqsService::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                              BtMemoryInit reason) const noexcept {
    (void)owner;
    // 되살린 memory의 옛 id는 relevant가 끝날 때 중단된 질의다 — 늘 비운다.
    BtNodeMemory<BtEqsQueryMemory>::Initialize(memory, reason).requestId = EnvQueryInvalidId;
}

void BtRuntimeRunEqsService::CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                                           BtMemoryClear reason) const noexcept {
    (void)reason;
    BtEqsQueryMemory& state = BtNodeMemory<BtEqsQueryMemory>::Get(memory);
    if (state.requestId == EnvQueryInvalidId) {
        return;
    }

    // UE 편집기 ensure — relevant가 끝나지 않고 memory를 치웠다(계약 위반).
    Log::Error(LogBehaviorTree,
               "Behavior tree ({Asset}) node ({Node}) memory was cleaned up with a running query "
               "#{Query}; aborting it",
               OwnerTemplate().AssetName(), NodeName(), state.requestId);
    const int32 running = state.requestId;
    state.requestId = EnvQueryInvalidId;
    AbortEqsNodeQuery(owner.GetWorld(), running);
}

void BtRuntimeRunEqsService::TickNode(BehaviorTreeComponent& owner, uint8* memory,
                                      float deltaSeconds) const noexcept {
    BtEqsQueryMemory& state = BtNodeMemory<BtEqsQueryMemory>::Get(memory);
    const ObjectHandle querier = EqsNodeQuerier(owner);
    // 앞 질의가 끝났을 때만 새 질의를 낸다(UE).
    if (!querier.IsNull() && state.requestId == EnvQueryInvalidId) {
        World* const world = &owner.GetWorld();
        const ObjectHandle component = owner.Handle();
        const BtRuntimeRunEqsService* const node = this;
        // 노드를 든 묶음을 쥐어 delegate보다 노드가 먼저 사라지지 않게 한다(13.7절).
        SharedPtr<const BehaviorTreeTemplateSet> templates = EqsNodeTemplates(owner, *this, memory);
        if (templates) {
            auto finished = EnvQueryFinishedDelegate::CreateLambda(
                [world, component, node,
                 templates = Move(templates)](const SharedPtr<EnvQueryResult>& result) noexcept {
                    node->OnQueryFinished(*world, component, result);
                });
            state.requestId = ExecuteEqsNodeRequest(owner, request_, querier, Move(finished));
        }
    }

    BtRuntimeService::TickNode(owner, memory, deltaSeconds);
}

void BtRuntimeRunEqsService::OnQueryFinished(
    World& world, ObjectHandle component, const SharedPtr<EnvQueryResult>& result) const noexcept {
    if (!result) {
        return;
    }

    // component가 죽었으면 트리와 함께 끝났다.
    (void)world.With<BehaviorTreeComponent>(component, [&](BehaviorTreeComponent& owner) noexcept {
        // 같은 트리를 재귀로 돌리면 노드를 담은 instance가 여럿이다 — id가 같은 memory다(13.12절
        // 차이 10).
        uint8* memory = nullptr;
        for (usize index = 0; index < owner.InstanceStackSize() && memory == nullptr; ++index) {
            const BtInstance* instance = owner.Instance(index);
            if (instance == nullptr || instance->tree != &OwnerTemplate()) {
                continue;
            }

            uint8* candidate = owner.NodeMemory(*this, static_cast<int32>(index));
            if (candidate != nullptr &&
                BtNodeMemory<BtEqsQueryMemory>::Get(candidate).requestId == result->queryId) {
                memory = candidate;
            }
        }

        // 자기 중단(OnCeaseRelevant·CleanupMemory)은 id를 이미 비웠다. 바깥에서 중단된 질의
        // (RemoveAllQueriesByQuerier 등)는 id를 비워 다음 tick에 다시 질의하게 한다.
        if (result->IsAborted()) {
            if (memory != nullptr) {
                BtNodeMemory<BtEqsQueryMemory>::Get(memory).requestId = EnvQueryInvalidId;
            }

            return;
        }

        if (memory == nullptr) {
            // UE ensureMsgf.
            Log::Error(LogBehaviorTree,
                       "Behavior tree ({Asset}) node ({Node}) got a finished query #{Query} while "
                       "it isn't waiting for it",
                       OwnerTemplate().AssetName(), NodeName(), result->queryId);
            return;
        }

        // 저장은 blackboard 관찰자를 동기로 부른다 — 그 안에서 트리가 멈추면 memory가 사라지므로
        // id를 먼저 비우고 저장 뒤에는 memory를 건드리지 않는다.
        BtNodeMemory<BtEqsQueryMemory>::Get(memory).requestId = EnvQueryInvalidId;
        (void)StoreEqsNodeResult(owner, *this, *result, key_, updateOnFail_, keyName_.View());
    });
}

void BtRuntimeRunEqsService::OnCeaseRelevant(BehaviorTreeComponent& owner,
                                             uint8* memory) const noexcept {
    BtEqsQueryMemory& state = BtNodeMemory<BtEqsQueryMemory>::Get(memory);
    // 비우고 중단한다 — 중단의 완료(Aborted)는 바로 불리고 무시된다.
    const int32 running = state.requestId;
    state.requestId = EnvQueryInvalidId;
    AbortEqsNodeQuery(owner.GetWorld(), running);
    BtRuntimeService::OnCeaseRelevant(owner, memory);
}

Result<void> BtRuntimeRunEqsService::StaticDescription(String& out) const noexcept {
    if (auto base = BtRuntimeService::StaticDescription(out); !base) {
        return base;
    }

    return out.TryAppend(description_.View());
}

Result<void> BtRuntimeRunEqsService::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                           const uint8* memory,
                                                           String& out) const noexcept {
    (void)owner;
    char storage[BtEqsRequestTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat(
            "request: {}", BtNodeMemory<BtEqsQueryMemory>::Get(memory).requestId);
        !formatted) {
        return formatted;
    }

    return out.TryAppend(text.View());
}

// --- task ---

BtTaskRunEqsQuery::BtTaskRunEqsQuery(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator), eqsRequest(allocator) {
    (void)nodeName.TryAssign("Run EQS Query");
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskRunEqsQuery::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    auto request = PrepareEnvQueryRequest(context, eqsRequest);
    if (!request) {
        return Created::Failure(request.Error());
    }

    auto key = PrepareEqsNodeKey(context, blackboardKey, request.Value());
    if (!key) {
        return Created::Failure(key.Error());
    }

    return context.MakeNode<BtRuntimeRunEqsQuery>(Move(request.Value()), key.Value().key,
                                                  updateBlackboardOnFail, Move(key.Value().name),
                                                  Move(key.Value().description));
}

BtRuntimeRunEqsQuery::BtRuntimeRunEqsQuery(EnvQueryPreparedRequest request, BlackboardKey key,
                                           bool updateOnFail, String keyName,
                                           String description) noexcept
    : request_(Move(request)), key_(key), updateOnFail_(updateOnFail), keyName_(Move(keyName)),
      description_(Move(description)) {
}

void BtRuntimeRunEqsQuery::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                            BtMemoryInit reason) const noexcept {
    (void)owner;
    BtNodeMemory<BtEqsQueryMemory>::Initialize(memory, reason).requestId = EnvQueryInvalidId;
}

BtNodeResult BtRuntimeRunEqsQuery::ExecuteTask(BehaviorTreeComponent& owner,
                                               uint8* memory) const noexcept {
    BtEqsQueryMemory& state = BtNodeMemory<BtEqsQueryMemory>::Get(memory);
    state.requestId = EnvQueryInvalidId;
    const ObjectHandle querier = EqsNodeQuerier(owner);
    if (querier.IsNull()) {
        return BtNodeResult::Failed;
    }

    World& world = owner.GetWorld();
    auto messageName = EqsQueryFinishedName(world);
    if (!messageName) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) node ({Node}) can't name the query finished message: "
                   "{Error}",
                   OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(messageName.Error()));
        return BtNodeResult::Failed;
    }

    World* const worldPointer = &world;
    const ObjectHandle component = owner.Handle();
    const BtRuntimeRunEqsQuery* const node = this;
    SharedPtr<const BehaviorTreeTemplateSet> templates = EqsNodeTemplates(owner, *this, memory);
    if (!templates) {
        return BtNodeResult::Failed;
    }

    auto finished = EnvQueryFinishedDelegate::CreateLambda(
        [worldPointer, component, node,
         templates = Move(templates)](const SharedPtr<EnvQueryResult>& result) noexcept {
            node->OnQueryFinished(*worldPointer, component, result);
        });
    const int32 id = ExecuteEqsNodeRequest(owner, request_, querier, Move(finished));
    if (id == EnvQueryInvalidId) {
        return BtNodeResult::Failed;
    }

    if (auto waiting = WaitForMessage(owner, messageName.Value(), EqsQueryRequestId(id));
        !waiting) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) node ({Node}) can't wait for query #{Query}: {Error}",
                   OwnerTemplate().AssetName(), NodeName(), id, ErrorCodeName(waiting.Error()));
        AbortEqsNodeQuery(world, id);
        return BtNodeResult::Failed;
    }

    state.requestId = id;
    return BtNodeResult::InProgress;
}

BtNodeResult BtRuntimeRunEqsQuery::AbortTask(BehaviorTreeComponent& owner,
                                             uint8* memory) const noexcept {
    BtEqsQueryMemory& state = BtNodeMemory<BtEqsQueryMemory>::Get(memory);
    const int32 running = state.requestId;
    state.requestId = EnvQueryInvalidId;
    AbortEqsNodeQuery(owner.GetWorld(), running);
    return BtNodeResult::Aborted;
}

void BtRuntimeRunEqsQuery::OnQueryFinished(World& world, ObjectHandle component,
                                           const SharedPtr<EnvQueryResult>& result) const noexcept {
    if (!result || result->IsAborted()) {
        return;
    }

    // component가 죽었으면 트리와 함께 끝났다(할 일 없음).
    auto stored =
        world.With<BehaviorTreeComponent>(component, [&](BehaviorTreeComponent& owner) noexcept {
            return StoreEqsNodeResult(owner, *this, *result, key_, updateOnFail_, keyName_.View());
        });
    if (!stored) {
        return;
    }

    // 저장의 blackboard 관찰자가 component를 끝냈으면 보낼 곳이 없다.
    if (!world.With<BehaviorTreeComponent>(component, [](BehaviorTreeComponent&) noexcept {})) {
        return;
    }

    auto messageName = EqsQueryFinishedName(world);
    if (!messageName) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) node ({Node}) can't name the query finished message: "
                   "{Error}",
                   OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(messageName.Error()));
        return;
    }

    // UE FAIMessage::Send(BrainComp, …) — component를 놓은 뒤 보낸다(brain을 빌린다). 받은 task가
    // OnMessage로 끝난다.
    SendAiMessage(world, component,
                  AiMessage(messageName.Value(), component, EqsQueryRequestId(result->queryId),
                            stored.Value() ? AiMessageStatus::Success : AiMessageStatus::Failure));
}

Result<void> BtRuntimeRunEqsQuery::StaticDescription(String& out) const noexcept {
    if (auto base = BtRuntimeTask::StaticDescription(out); !base) {
        return base;
    }

    return out.TryAppend(description_.View());
}

Result<void> BtRuntimeRunEqsQuery::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                         const uint8* memory,
                                                         String& out) const noexcept {
    (void)owner;
    char storage[BtEqsRequestTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat(
            "request: {}", BtNodeMemory<BtEqsQueryMemory>::Get(memory).requestId);
        !formatted) {
        return formatted;
    }

    return out.TryAppend(text.View());
}

} // namespace rocks
