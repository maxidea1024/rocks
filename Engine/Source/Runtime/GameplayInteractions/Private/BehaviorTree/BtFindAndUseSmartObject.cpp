#include "../GameplayInteractionsLog.h"
#include "BtRuntimeFindAndUseSmartObject.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Runtime/BtInstance.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Eqs/EnvQueryTemplate.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <GameplayInteractions/Ai/AiTaskUseSmartObject.h>
#include <GameplayInteractions/BehaviorTree/BtTaskFindAndUseSmartObject.h>
#include <GameplayInteractions/Eqs/EnvQueryItemTypeSmartObject.h>
#include <GameplayInteractions/StateTreeInteractionBehavior.generated.h>
#include <Object/ClassRef.h>
#include <Object/InstancedStruct.h>
#include <Object/Interface.h>
#include <Object/ObjectRegistry.h>
#include <SmartObjects/SmartObjectActorUser.generated.h>
#include <SmartObjects/SmartObjectActorUser.h>
#include <SmartObjects/SmartObjectTemplate.h>
#include <Tags/ITagOwner.generated.h>
#include <Tags/ITagOwner.h>
#include <Tags/TagValues.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 자리를 찾아서 쓰는 behavior tree task다(UE BTTask_FindAndUseGameplayBehaviorSmartObject.cpp —
// Docs/Design/SmartObject 6.4절).
namespace rocks {

namespace {

// 설명에 넣는 반경 글자의 상한이다.
constexpr usize RadiusTextBytes = 64;

// 이 task는 늘 끝까지 기다린다.
ValueOrBlackboardKeyBool AlwaysWait() noexcept {
    ValueOrBlackboardKeyBool wait;
    wait.defaultValue = true;
    return wait;
}

ObjectHandle PawnOf(BehaviorTreeComponent& owner) noexcept {
    const auto pawn = owner.GetWorld().With<AiController>(
        owner.AiOwner(), [](AiController& controller) noexcept { return controller.PawnHandle(); });
    return pawn ? pawn.Value() : ObjectHandle{};
}

Result<void> CopyTagQuery(const tags::TagQuery& source, tags::TagQuery& out) noexcept {
    if (auto copied = out.expressions.TryAppend(source.expressions.View()); !copied) {
        return copied;
    }

    return out.tags.TryAppend(source.tags.View());
}

// actor가 가진 태그를 out에 넣는다. 태그를 가질 수 없는 Actor면 빈다.
Result<void> CopyOwnedTags(World& world, ObjectHandle actor, tags::TagSet& out) noexcept {
    auto borrow = world.Resolve<Object>(actor);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    const auto owner = ObjectCast<tags::ITagOwner>(borrow.Value());
    if (!owner || owner.Value() == nullptr) {
        return Result<void>::Success();
    }

    const tags::TagIdSet* const owned = owner.Value()->OwnedTags();
    return owned != nullptr ? tags::TryFromTagIdSet(*owned, out) : Result<void>::Success();
}

Result<InstancedStruct<>> MakeActorUser(World& world, ObjectHandle actor) noexcept {
    using Made = Result<InstancedStruct<>>;
    InstancedStruct<> user;
    ObjectRegistry& registry = world.Objects();
    if (auto made =
            user.Emplace<SmartObjectActorUser>(registry.Types(), registry.ObjectAllocator());
        !made) {
        return Made::Failure(made.Error());
    }

    user.Get<SmartObjectActorUser>()->userActor = WeakObjectRef<Actor>(actor);
    return Made::Success(Move(user));
}

// slot에 이 task가 돌릴 행동이 있는지다.
bool HasInteraction(const SmartObjectSubsystem& objects, SmartObjectSlotHandle slot) noexcept {
    const SharedPtr<const SmartObjectTemplate> definition = objects.Definition(slot.object);
    return definition && slot.slot < definition->Slots().Size() &&
           definition->FindBehavior(slot.slot, TypeIdOf<StateTreeInteractionBehavior>()) != nullptr;
}

// 성공한 질의의 결과에서 이 task가 쓸 수 있는 자리를 점수 순서대로 out에 넣는다. 오류:
// TypeMismatch(결과가 Smart Object item이 아니다), 할당 실패.
Result<void> CollectQuerySlots(const SmartObjectSubsystem& objects, const EnvQueryResult& result,
                               Array<SmartObjectSlotHandle>& out) noexcept {
    if (result.items.IsEmpty()) {
        return Result<void>::Success();
    }

    if (result.itemType == nullptr ||
        !result.itemType->IsChildOf(EnvQueryItemTypeSmartObject::Get())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    for (usize index = 0; index < result.items.Size(); ++index) {
        const SmartObjectSlotHandle slot =
            EnvQueryItemTypeSmartObject::Value(result.ItemRawMemory(index)).slot;
        if (!HasInteraction(objects, slot)) {
            continue;
        }

        if (auto added = out.TryPushBack(slot); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// "{기반}: {질의 또는 반경}"의 뒤쪽이다.
Result<void> DescribeSearch(BtFindSmartObjectSettings& settings) noexcept {
    if (settings.request.Query()) {
        if (auto added = settings.description.TryAppend(": EQS query "); !added) {
            return added;
        }

        return settings.description.TryAppend(settings.request.Query()->Name());
    }

    char storage[RadiusTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    if (auto formatted = text.TryAppendFormat(": radius {:.0f} cm", settings.radius); !formatted) {
        return formatted;
    }

    return settings.description.TryAppend(text.View());
}

} // namespace

// --- 에셋 노드 ---

BtTaskFindAndUseSmartObject::BtTaskFindAndUseSmartObject(Allocator& allocator) noexcept
    : BtTaskGameplayTaskBase(allocator), activityRequirements(allocator), eqsRequest(allocator) {
    static_cast<void>(nodeName.TryAssign("Find and Use Smart Object"));
    // 결과를 차례로 예약해 보므로 모두 받는다.
    eqsRequest.runMode = EnvQueryRunMode::AllMatching;
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskFindAndUseSmartObject::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    if (!activityRequirements.IsEmpty() && !tags::IsWellFormed(activityRequirements)) {
        Log::Error(LogGameplayInteractions,
                   "Behavior tree ({Asset}) task ({Node}) has a broken activity tag query",
                   context.TreeName(), context.NodeName());
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (!waitForGameplayTask.defaultValue || !waitForGameplayTask.key.IsNone()) {
        Log::Warning(LogGameplayInteractions,
                     "Behavior tree ({Asset}) task ({Node}) always waits until the smart object "
                     "is used; Wait For Gameplay Task is ignored",
                     context.TreeName(), context.NodeName());
    }

    BtFindSmartObjectSettings settings(context.NodeAllocator());
    if (auto copied = CopyTagQuery(activityRequirements, settings.activityRequirements); !copied) {
        return Created::Failure(copied.Error());
    }

    // 질의가 없는 것은 이 task의 정상 설정이므로 준비하지 않는다.
    if (!eqsRequest.queryTemplate.Handle().IsNull()) {
        auto request = PrepareEnvQueryRequest(context, eqsRequest);
        if (!request) {
            return Created::Failure(request.Error());
        }

        settings.request = Move(request.Value());
    }

    settings.claimPriority = claimPriority;
    settings.radius = static_cast<double>(radius);
    settings.moveTo = moveTo;
    if (auto described = DescribeSearch(settings); !described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeFindAndUseSmartObject>(Move(settings));
}

// --- 실행 노드 ---

BtRuntimeFindAndUseSmartObject::BtRuntimeFindAndUseSmartObject(
    BtFindSmartObjectSettings settings) noexcept
    : BtRuntimeGameplayTaskBase(AlwaysWait()), settings_(Move(settings)) {
}

void BtRuntimeFindAndUseSmartObject::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                                      BtMemoryInit reason) const noexcept {
    static_cast<void>(owner);
    // 보관한 memory의 질의는 이미 중단됐다.
    BtNodeMemory<BtFindSmartObjectMemory>::Initialize(memory, reason).queryId = EnvQueryInvalidId;
}

BtNodeResult BtRuntimeFindAndUseSmartObject::ExecuteTask(BehaviorTreeComponent& owner,
                                                         uint8* memory) const noexcept {
    BtNodeMemory<BtFindSmartObjectMemory>::Get(memory).queryId = EnvQueryInvalidId;
    World& world = owner.GetWorld();
    const ObjectHandle pawn = PawnOf(owner);
    auto* const objects = world.GetSubsystem<SmartObjectSubsystem>();
    if (pawn.IsNull() || objects == nullptr) {
        Log::Warning(LogGameplayInteractions,
                     "Behavior tree ({Asset}) task ({Node}) needs {Missing}",
                     OwnerTemplate().AssetName(), NodeName(),
                     pawn.IsNull() ? StringView("a controller with a pawn")
                                   : StringView("a world with smart objects"));
        return BtNodeResult::Failed;
    }

    if (settings_.request.Query()) {
        return StartQuery(owner, memory, pawn);
    }

    Array<SmartObjectSlotHandle> slots(world.Objects().ObjectAllocator());
    if (auto searched = FindAround(world, *objects, pawn, slots); !searched) {
        Log::Error(LogGameplayInteractions,
                   "Behavior tree ({Asset}) task ({Node}) can't search smart objects: {Error}",
                   OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(searched.Error()));
        return BtNodeResult::Failed;
    }

    const SmartObjectClaimHandle claim = ClaimFirst(world, *objects, pawn, slots.View());
    return claim.IsSet() ? UseClaim(owner, memory, *objects, claim) : BtNodeResult::Failed;
}

BtNodeResult BtRuntimeFindAndUseSmartObject::AbortTask(BehaviorTreeComponent& owner,
                                                       uint8* memory) const noexcept {
    // 중단한 질의의 완료 알림은 바로 온다. 먼저 비워서 무시한다.
    BtFindSmartObjectMemory& state = BtNodeMemory<BtFindSmartObjectMemory>::Get(memory);
    const int32 running = state.queryId;
    state.queryId = EnvQueryInvalidId;
    auto* const queries = owner.GetWorld().GetSubsystem<EnvQueryManager>();
    if (running != EnvQueryInvalidId && queries != nullptr) {
        static_cast<void>(queries->AbortQuery(running));
    }

    return BtRuntimeGameplayTaskBase::AbortTask(owner, memory);
}

BtNodeResult
BtRuntimeFindAndUseSmartObject::DetermineGameplayTaskResult(const AiTask& task) const noexcept {
    // 이 노드가 시작하는 task는 UseClaim의 것뿐이다.
    return static_cast<const AiTaskUseSmartObject&>(task).WasSuccessful() ? BtNodeResult::Succeeded
                                                                          : BtNodeResult::Failed;
}

Result<void> BtRuntimeFindAndUseSmartObject::StaticDescription(String& out) const noexcept {
    if (auto base = BtRuntimeGameplayTaskBase::StaticDescription(out); !base) {
        return base;
    }

    return out.TryAppend(settings_.description.View());
}

BtNodeResult BtRuntimeFindAndUseSmartObject::StartQuery(BehaviorTreeComponent& owner, uint8* memory,
                                                        ObjectHandle pawn) const noexcept {
    World* const world = &owner.GetWorld();
    const ObjectHandle component = owner.Handle();
    // 노드를 가진 template을 쥐어서 노드가 알림보다 오래 산다.
    SharedPtr<const BehaviorTreeTemplateSet> templates =
        owner.InstanceTemplates(owner.FindInstanceOwningMemory(memory));
    auto finished = EnvQueryFinishedDelegate::CreateLambda(
        [world, component, node = this,
         templates = Move(templates)](const SharedPtr<EnvQueryResult>& result) noexcept {
            node->OnQueryFinished(*world, component, result);
        });

    int32 id = EnvQueryInvalidId;
    const auto ran = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        id = settings_.request.Execute(*world, pawn, &blackboard, Move(finished));
    });
    if (!ran) {
        id = settings_.request.Execute(*world, pawn, nullptr, Move(finished));
    }

    BtNodeMemory<BtFindSmartObjectMemory>::Get(memory).queryId = id;
    return id != EnvQueryInvalidId ? BtNodeResult::InProgress : BtNodeResult::Failed;
}

uint8* BtRuntimeFindAndUseSmartObject::FindWaitingMemory(BehaviorTreeComponent& owner,
                                                         int32 queryId) const noexcept {
    // 같은 트리를 재귀로 돌리면 이 노드를 담은 instance가 여럿이다.
    for (usize index = 0; index < owner.InstanceStackSize(); ++index) {
        const BtInstance* const instance = owner.Instance(index);
        if (instance == nullptr || instance->tree != &OwnerTemplate()) {
            continue;
        }

        uint8* const memory = owner.NodeMemory(*this, static_cast<int32>(index));
        if (memory != nullptr &&
            BtNodeMemory<BtFindSmartObjectMemory>::Get(memory).queryId == queryId) {
            return memory;
        }
    }

    return nullptr;
}

void BtRuntimeFindAndUseSmartObject::OnQueryFinished(
    World& world, ObjectHandle component, const SharedPtr<EnvQueryResult>& result) const noexcept {
    if (!result) {
        return;
    }

    // component가 없어졌으면 트리도 끝났다.
    static_cast<void>(
        world.With<BehaviorTreeComponent>(component, [&](BehaviorTreeComponent& owner) noexcept {
            // 이 노드가 중단한 질의면 기다리는 memory가 없다.
            const int32 query = result->queryId;
            if (FindWaitingMemory(owner, query) == nullptr) {
                return;
            }

            const ObjectHandle pawn = PawnOf(owner);
            auto* const objects = world.GetSubsystem<SmartObjectSubsystem>();
            SmartObjectClaimHandle claim;
            if (result->IsSuccessful() && !pawn.IsNull() && objects != nullptr) {
                Array<SmartObjectSlotHandle> slots(world.Objects().ObjectAllocator());
                if (auto collected = CollectQuerySlots(*objects, *result, slots); !collected) {
                    Log::Error(
                        LogGameplayInteractions,
                        "Behavior tree ({Asset}) task ({Node}) can't use the {Item} items of "
                        "its EQS query: {Error}",
                        OwnerTemplate().AssetName(), NodeName(),
                        result->itemType != nullptr ? result->itemType->Name()
                                                    : StringView("unknown"),
                        ErrorCodeName(collected.Error()));
                } else {
                    claim = ClaimFirst(world, *objects, pawn, slots.View());
                }
            }

            // 예약 event를 받은 쪽이 트리를 멈췄을 수 있다.
            uint8* const memory = FindWaitingMemory(owner, query);
            if (memory == nullptr) {
                if (claim.IsSet()) {
                    static_cast<void>(objects->ReleaseSlot(claim));
                }

                return;
            }

            const BtNodeResult used =
                claim.IsSet() ? UseClaim(owner, memory, *objects, claim) : BtNodeResult::Failed;
            // 자리를 쓰기 시작하면서도 트리를 멈출 수 있다. 멈췄으면 노드도 이미 끝났다.
            uint8* const waiting = FindWaitingMemory(owner, query);
            if (waiting == nullptr) {
                return;
            }

            BtNodeMemory<BtFindSmartObjectMemory>::Get(waiting).queryId = EnvQueryInvalidId;
            if (used != BtNodeResult::InProgress) {
                FinishLatentTask(owner, used);
            }
        }));
}

Result<void>
BtRuntimeFindAndUseSmartObject::FindAround(World& world, SmartObjectSubsystem& objects,
                                           ObjectHandle pawn,
                                           Array<SmartObjectSlotHandle>& out) const noexcept {
    const auto center =
        world.With<Actor>(pawn, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    if (!center) {
        return Result<void>::Failure(center.Error());
    }

    SmartObjectRequestFilter filter(world.Objects().ObjectAllocator());
    filter.claimPriority = settings_.claimPriority;
    if (auto added = filter.behaviorClasses.TryPushBack(
            ClassRef<SmartObjectBehaviorDefinition>(TypeIdOf<StateTreeInteractionBehavior>()));
        !added) {
        return added;
    }

    if (auto copied = CopyTagQuery(settings_.activityRequirements, filter.activityRequirements);
        !copied) {
        return copied;
    }

    if (auto copied = CopyOwnedTags(world, pawn, filter.userTags); !copied) {
        return copied;
    }

    const auto user = MakeActorUser(world, pawn);
    if (!user) {
        return Result<void>::Failure(user.Error());
    }

    const Vec3d extent(settings_.radius, settings_.radius, settings_.radius);
    const Box<double> box{center.Value() - extent, center.Value() + extent};
    return objects.FindSmartObjects(box, filter, user.Value(), out);
}

SmartObjectClaimHandle
BtRuntimeFindAndUseSmartObject::ClaimFirst(World& world, SmartObjectSubsystem& objects,
                                           ObjectHandle pawn,
                                           Span<const SmartObjectSlotHandle> slots) const noexcept {
    for (const SmartObjectSlotHandle slot : slots) {
        auto user = MakeActorUser(world, pawn);
        if (!user) {
            Log::Error(LogGameplayInteractions,
                       "Behavior tree ({Asset}) task ({Node}) can't claim a slot: {Error}",
                       OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(user.Error()));
            break;
        }

        // 찾은 뒤에 남이 먼저 예약했으면 다음 자리로 간다.
        const auto claim = objects.ClaimSlot(slot, settings_.claimPriority, Move(user.Value()));
        if (claim) {
            return claim.Value();
        }
    }

    return SmartObjectClaimHandle{};
}

BtNodeResult
BtRuntimeFindAndUseSmartObject::UseClaim(BehaviorTreeComponent& owner, uint8* memory,
                                         SmartObjectSubsystem& objects,
                                         const SmartObjectClaimHandle& claim) const noexcept {
    const auto made = NewBtAiTask<AiTaskUseSmartObject>(owner, memory);
    if (!made) {
        static_cast<void>(objects.ReleaseSlot(claim));
        return BtNodeResult::Failed;
    }

    AiTaskUseSmartObject& task = *made.Value();
    UseSmartObjectSetup setup;
    setup.claim = claim;
    setup.moveTo = settings_.moveTo;
    // 이 task를 돌리는 behavior tree까지 멈추면 안 된다.
    setup.lockAiLogic = false;
    if (auto ready = task.SetUp(setup); !ready) {
        Log::Error(LogGameplayInteractions,
                   "Behavior tree ({Asset}) task ({Node}) can't use its slot: {Error}",
                   OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(ready.Error()));
        static_cast<void>(objects.ReleaseSlot(claim));
        task.EndTask();
        return BtNodeResult::Failed;
    }

    return StartGameplayTask(owner, memory, task);
}

} // namespace rocks
