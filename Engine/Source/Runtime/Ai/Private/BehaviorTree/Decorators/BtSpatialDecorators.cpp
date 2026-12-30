#include "../../AiLog.h"
#include "../BtNodeText.h"
#include "../BtSelectorRules.h"
#include "../BtSpatialRules.h"
#include "../Values/ValueOrBlackboardKeyRules.h"
#include "BtRuntimeConeCheck.h"
#include "BtRuntimeDoesPathExist.h"
#include "BtRuntimeIsAtLocation.h"
#include "BtRuntimeKeepInCone.h"
#include "BtRuntimeReachedMoveGoal.h"

#include <Ai/Eqs/EnvQueryTypes.h>
#include <Ai/AiTypes.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.generated.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorConeCheck.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorDoesPathExist.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorIsAtLocation.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorKeepInCone.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorReachedMoveGoal.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardData.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Controller.generated.h>
#include <World/Actor.generated.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathResult.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/SceneComponent.generated.h>

// AI4b2 공간 decorator다(UE BTDecorator_ConeCheck·_KeepInCone·_DoesPathExist·_IsAtLocation·
// _ReachedMoveGoal — Docs/Design/AiRuntime 8.13절).
namespace rocks {

namespace {

// 각 설명의 소수 자리 없는 형식이다(UE "%.0f").
constexpr StringView BtConeAngleFormat = "Angle: {:.0f}";

// Actor·Vector만 받는 선택자 filter를 단다(UE AddObjectFilter(AActor)·AddVectorFilter).
void AddActorOrVectorFilter(BlackboardKeySelector& selector) noexcept {
    (void)selector.AddObjectFilter(TypeIdOf<Actor>());
    (void)selector.AddVectorFilter();
}

// 각 설명 `Angle: {각} ({inside|outside} cone)`을 붙인다.
Result<void> AppendConeAngle(String& out, double cosine, double halfAngleDot) noexcept {
    const double degrees = math::RadiansToDegrees(math::Acos(math::Clamp(cosine, -1.0, 1.0)));
    auto angle = value_or_key::AppendFormatted(out, BtConeAngleFormat, degrees);
    if (!angle) {
        return angle;
    }

    return out.TryAppend(cosine < halfAngleDot ? StringView(" (outside cone)")
                                               : StringView(" (inside cone)"));
}

// owner의 AI controller에서 function(AiController&)을 부른다(없으면 실패).
template <class Function>
auto WithAiController(const BehaviorTreeComponent& owner, Function&& function) noexcept {
    return owner.GetWorld().template With<rocks::AiController>(owner.AiOwner(),
                                                               Forward<Function>(function));
}

} // namespace

// --- BtDecoratorConeCheck ---

BtDecoratorConeCheck::BtDecoratorConeCheck(Allocator& allocator) noexcept
    : BtDecorator(allocator), coneOrigin(allocator), coneDirection(allocator), observed(allocator) {
    (void)nodeName.TryAssign("Cone Check");
    coneHalfAngle.defaultValue = 45.0f;
    AddActorOrVectorFilter(coneOrigin);
    AddActorOrVectorFilter(coneDirection);
    coneDirection.AllowNoneAsValue(true);
    AddActorOrVectorFilter(observed);
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorConeCheck::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector origin(context.NodeAllocator());
    BlackboardKeySelector direction(context.NodeAllocator());
    BlackboardKeySelector target(context.NodeAllocator());
    Result<void> resolved = context.ResolveKeySelector(coneOrigin, origin);
    if (resolved) {
        resolved = context.ResolveKeySelector(coneDirection, direction);
    }

    if (resolved) {
        resolved = context.ResolveKeySelector(observed, target);
    }

    if (!resolved) {
        return Created::Failure(resolved.Error());
    }

    ValueOrBlackboardKeyFloat halfAngle = coneHalfAngle;
    (void)halfAngle.ResolveKey(context, "coneHalfAngle");
    // UE "%s: is %s in +- %s degrees %s-%s cone".
    String description(context.NodeAllocator());
    auto described = description.TryAppend("is ");
    if (described) {
        described = bt_text::AppendSelectorName(context, observed, description);
    }

    if (described) {
        described = description.TryAppend(" in +- ");
    }

    if (described) {
        described = halfAngle.Describe(context, description);
    }

    if (described) {
        described = description.TryAppend(" degrees ");
    }

    if (described) {
        described = bt_text::AppendSelectorName(context, coneOrigin, description);
    }

    if (described) {
        described = description.TryAppend("-");
    }

    if (described) {
        described = bt_text::AppendSelectorName(context, coneDirection, description);
    }

    if (described) {
        described = description.TryAppend(" cone");
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    // None 방향만 origin 회전이다(UE ConeDirection.IsNone()). 이름이 있는데 풀리지 않으면 실행 때
    // 거짓이다(UE GetLocationFromEntry 실패).
    return context.MakeNode<BtRuntimeConeCheck>(
        halfAngle, origin.SelectedKeyId(), direction.SelectedKeyId(),
        coneDirection.selectedKeyName.IsNone(), target.SelectedKeyId(), Move(description));
}

BtRuntimeConeCheck::BtRuntimeConeCheck(const ValueOrBlackboardKeyFloat& halfAngle,
                                       BlackboardKey origin, BlackboardKey direction,
                                       bool directionFromOriginRotation, BlackboardKey observed,
                                       String description) noexcept
    : halfAngle_(halfAngle), origin_(origin), direction_(direction), observed_(observed),
      description_(Move(description)), directionFromOriginRotation_(directionFromOriginRotation) {
    notifyBecomeRelevant_ = true;
    notifyTick_ = true;
}

void BtRuntimeConeCheck::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                          BtMemoryInit reason) const noexcept {
    (void)owner;
    BtNodeMemory<Memory>::Initialize(memory, reason);
}

bool BtRuntimeConeCheck::Directions(const BehaviorTreeComponent& owner, Vec3d& cone,
                                    Vec3d& toObserved) const noexcept {
    // UE CalculateDirection(Origin, Observed)·(Origin, ConeDirection).
    auto found = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        Vec3d origin;
        Vec3d target;
        if (!blackboard.GetLocationFromEntry(origin_, origin) ||
            !blackboard.GetLocationFromEntry(observed_, target)) {
            return false;
        }

        toObserved = (target - origin).NormalizedOr(Vec3d::Zero());
        if (directionFromOriginRotation_) {
            Rotator<double> rotation;
            if (!blackboard.GetRotationFromEntry(origin_, rotation)) {
                return false;
            }

            cone = rotation.Vector();
            return true;
        }

        Vec3d end;
        if (direction_ == InvalidBlackboardKey ||
            !blackboard.GetLocationFromEntry(direction_, end)) {
            return false;
        }

        cone = (end - origin).NormalizedOr(Vec3d::Zero());
        return true;
    });
    return found && found.Value();
}

bool BtRuntimeConeCheck::Condition(const BehaviorTreeComponent& owner) const noexcept {
    Vec3d cone;
    Vec3d toObserved;
    return Directions(owner, cone, toObserved) &&
           bt_spatial::CosineAngle2D(cone, toObserved) >
               bt_spatial::HalfAngleDot(halfAngle_.GetValue(owner));
}

bool BtRuntimeConeCheck::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                    uint8* memory) const noexcept {
    (void)memory;
    return Condition(owner);
}

void BtRuntimeConeCheck::OnBecomeRelevant(BehaviorTreeComponent& owner,
                                          uint8* memory) const noexcept {
    BtNodeMemory<Memory>::Get(memory).lastRawResult = Condition(owner);
}

void BtRuntimeConeCheck::TickNode(BehaviorTreeComponent& owner, uint8* memory,
                                  float deltaSeconds) const noexcept {
    // UE TickNode: 결과가 바뀌면 다시 평가를 요청한다.
    (void)deltaSeconds;
    Memory& state = BtNodeMemory<Memory>::Get(memory);
    const bool result = Condition(owner);
    if (result != state.lastRawResult) {
        state.lastRawResult = result;
        owner.RequestBranchEvaluation(*this);
    }
}

Result<void> BtRuntimeConeCheck::StaticDescription(String& out) const noexcept {
    return bt_text::AppendDecoratorDescription(*this, description_.View(), out);
}

Result<void> BtRuntimeConeCheck::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                       const uint8* memory,
                                                       String& out) const noexcept {
    (void)memory;
    Vec3d cone;
    Vec3d toObserved;
    if (!Directions(owner, cone, toObserved)) {
        return Result<void>::Success();
    }

    return AppendConeAngle(out, bt_spatial::CosineAngle2D(cone, toObserved),
                           bt_spatial::HalfAngleDot(halfAngle_.GetValue(owner)));
}

// --- BtDecoratorKeepInCone ---

BtDecoratorKeepInCone::BtDecoratorKeepInCone(Allocator& allocator) noexcept
    : BtDecorator(allocator), coneOrigin(allocator), observed(allocator) {
    (void)nodeName.TryAssign("Keep in Cone");
    coneHalfAngle.defaultValue = 45.0f;
    AddActorOrVectorFilter(coneOrigin);
    AddActorOrVectorFilter(observed);
    flowAbortMode = BtFlowAbortMode::Self;
    allowAbortLowerPriority_ = false;
    allowAbortNone_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorKeepInCone::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector origin(context.NodeAllocator());
    BlackboardKeySelector target(context.NodeAllocator());
    Result<void> resolved = bt_selector::ResolveSelectorOrSelf(context, coneOrigin, origin);
    if (resolved) {
        resolved = context.ResolveKeySelector(observed, target);
    }

    if (!resolved) {
        return Created::Failure(resolved.Error());
    }

    ValueOrBlackboardKeyFloat halfAngle = coneHalfAngle;
    (void)halfAngle.ResolveKey(context, "coneHalfAngle");
    // UE "%s: %s in +- %s degree cone of initial direction [%s-%s]".
    String description(context.NodeAllocator());
    auto described = bt_text::AppendSelectorName(context, observed, description);
    if (described) {
        described = description.TryAppend(" in +- ");
    }

    if (described) {
        described = halfAngle.Describe(context, description);
    }

    if (described) {
        described = description.TryAppend(" degree cone of initial direction [");
    }

    if (described) {
        described = bt_text::AppendSelectorName(context, origin, description);
    }

    if (described) {
        described = description.TryAppend("-");
    }

    if (described) {
        described = bt_text::AppendSelectorName(context, observed, description);
    }

    if (described) {
        described = description.TryAppend("]");
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeKeepInCone>(halfAngle, origin.SelectedKeyId(),
                                                 target.SelectedKeyId(), Move(description));
}

BtRuntimeKeepInCone::BtRuntimeKeepInCone(const ValueOrBlackboardKeyFloat& halfAngle,
                                         BlackboardKey origin, BlackboardKey observed,
                                         String description) noexcept
    : halfAngle_(halfAngle), origin_(origin), observed_(observed), description_(Move(description)) {
    notifyBecomeRelevant_ = true;
    notifyTick_ = true;
}

void BtRuntimeKeepInCone::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                           BtMemoryInit reason) const noexcept {
    (void)owner;
    BtNodeMemory<Memory>::Initialize(memory, reason);
}

bool BtRuntimeKeepInCone::CurrentDirection(const BehaviorTreeComponent& owner,
                                           Vec3d& out) const noexcept {
    auto found = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        Vec3d origin;
        Vec3d target;
        if (!blackboard.GetLocationFromEntry(origin_, origin) ||
            !blackboard.GetLocationFromEntry(observed_, target)) {
            return false;
        }

        out = (target - origin).NormalizedOr(Vec3d::Zero());
        return true;
    });
    return found && found.Value();
}

void BtRuntimeKeepInCone::OnBecomeRelevant(BehaviorTreeComponent& owner,
                                           uint8* memory) const noexcept {
    // UE OnBecomeRelevant: 방향을 구하지 못하면 (1, 0, 0)이다.
    Vec3d initial = Vec3d::UnitX();
    (void)CurrentDirection(owner, initial);
    BtNodeMemory<Memory>::Get(memory).initialDirection = initial;
}

void BtRuntimeKeepInCone::TickNode(BehaviorTreeComponent& owner, uint8* memory,
                                   float deltaSeconds) const noexcept {
    // UE TickNode: cone 밖(반전이면 안)이면 실행을 요청한다.
    (void)deltaSeconds;
    Vec3d current = Vec3d::UnitX();
    if (!CurrentDirection(owner, current)) {
        return;
    }

    const double angle =
        bt_spatial::CosineAngle2D(BtNodeMemory<Memory>::Get(memory).initialDirection, current);
    const double halfAngleDot = bt_spatial::HalfAngleDot(halfAngle_.GetValue(owner));
    if (angle < halfAngleDot || (InverseCondition() && angle > halfAngleDot)) {
        owner.RequestBranchEvaluation(*this);
    }
}

Result<void> BtRuntimeKeepInCone::StaticDescription(String& out) const noexcept {
    return bt_text::AppendDecoratorDescription(*this, description_.View(), out);
}

Result<void> BtRuntimeKeepInCone::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                        const uint8* memory,
                                                        String& out) const noexcept {
    Vec3d current = Vec3d::UnitX();
    if (!CurrentDirection(owner, current)) {
        return Result<void>::Success();
    }

    return AppendConeAngle(
        out, bt_spatial::CosineAngle2D(BtNodeMemory<Memory>::Get(memory).initialDirection, current),
        bt_spatial::HalfAngleDot(halfAngle_.GetValue(owner)));
}

// --- BtDecoratorDoesPathExist ---

BtDecoratorDoesPathExist::BtDecoratorDoesPathExist(Allocator& allocator) noexcept
    : BtDecorator(allocator), blackboardKeyA(allocator), blackboardKeyB(allocator),
      filter(allocator) {
    (void)nodeName.TryAssign("Does path exist");
    AddActorOrVectorFilter(blackboardKeyA);
    AddActorOrVectorFilter(blackboardKeyB);
    pathQueryType.enumType = TypeIdOf<BtPathExistenceQueryType>();
    pathQueryType.defaultValue = static_cast<uint8>(BtPathExistenceQueryType::HierarchicalQuery);
    allowAbortLowerPriority_ = false;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorDoesPathExist::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector from(context.NodeAllocator());
    BlackboardKeySelector to(context.NodeAllocator());
    Result<void> resolved = bt_selector::ResolveSelectorOrSelf(context, blackboardKeyA, from);
    if (resolved) {
        resolved = context.ResolveKeySelector(blackboardKeyB, to);
    }

    if (!resolved) {
        return Created::Failure(resolved.Error());
    }

    ValueOrBlackboardKeyEnum queryType = pathQueryType;
    (void)queryType.ResolveKey(context, "pathQueryType");
    NavQueryFilter copy(context.NodeAllocator());
    if (overrideFilter) {
        if (auto copied = copy.TryCopyFrom(filter); !copied) {
            return Created::Failure(copied.Error());
        }
    }

    // UE "%s: Find path from %s to %s (mode:%s)".
    String description(context.NodeAllocator());
    auto described = description.TryAppend("Find path from ");
    if (described) {
        described = bt_text::AppendSelectorName(context, from, description);
    }

    if (described) {
        described = description.TryAppend(" to ");
    }

    if (described) {
        described = bt_text::AppendSelectorName(context, blackboardKeyB, description);
    }

    if (described) {
        described = description.TryAppend(" (mode:");
    }

    if (described) {
        described = queryType.Describe(context, description);
    }

    if (described) {
        described = description.TryAppend(")");
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeDoesPathExist>(from.SelectedKeyId(), to.SelectedKeyId(),
                                                    queryType, overrideFilter, Move(copy),
                                                    Move(description));
}

BtRuntimeDoesPathExist::BtRuntimeDoesPathExist(BlackboardKey from, BlackboardKey to,
                                               const ValueOrBlackboardKeyEnum& queryType,
                                               bool overrideFilter, NavQueryFilter filter,
                                               String description) noexcept
    : from_(from), to_(to), queryType_(queryType), filter_(Move(filter)),
      description_(Move(description)), overrideFilter_(overrideFilter) {
}

bool BtRuntimeDoesPathExist::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                        uint8* memory) const noexcept {
    // UE CalculateRawConditionValue.
    (void)memory;
    Vec3d from;
    Vec3d to;
    auto located = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        return blackboard.GetLocationFromEntry(from_, from) &&
               blackboard.GetLocationFromEntry(to_, to);
    });
    if (!located || !located.Value() || owner.AiOwner().IsNull()) {
        return false;
    }

    World& world = owner.GetWorld();
    NavigationSystem* navigation = world.GetNavigationSystem();
    if (navigation == nullptr) {
        return false;
    }

    const auto queryType = static_cast<BtPathExistenceQueryType>(queryType_.GetValue(owner));
    auto found = WithAiController(owner, [&](rocks::AiController& controller) noexcept {
        auto agent = world.With<PathFollowingComponent>(
            controller.PathFollowingHandle(),
            [](PathFollowingComponent& value) noexcept { return value.AgentProperties(); });
        const NavAgentProperties properties = agent ? agent.Value() : NavAgentProperties{};
        // filter 대상이 없으면 navmesh 기본 filter다(UE GetQueryFilter(None) = null — controller
        // 기본 filter는 MoveTo 계열만 쓴다).
        const NavQueryFilter* filter = overrideFilter_ ? &filter_ : nullptr;
        if (queryType == BtPathExistenceQueryType::NavmeshRaycast2D) {
            const NavRaycastResult hit = navigation->Raycast(from, to, properties, filter);
            return hit.result == NavQueryResult::Success && !hit.hit;
        }

        // 계층 질의는 Rocks에 없어 부분 경로 금지 경로 찾기다(8.14절).
        NavPathQuery query;
        query.start = from;
        query.end = to;
        query.filter = filter;
        query.allowPartialPaths = false;
        const NavPathResult path = navigation->FindPath(query, properties);
        return path.result == NavQueryResult::Success;
    });
    return found && found.Value();
}

Result<void> BtRuntimeDoesPathExist::StaticDescription(String& out) const noexcept {
    return bt_text::AppendDecoratorDescription(*this, description_.View(), out);
}

// --- BtDecoratorIsAtLocation ---

BtDecoratorIsAtLocation::BtDecoratorIsAtLocation(Allocator& allocator) noexcept
    : BtDecoratorBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Is At Location");
    useNavAgentGoalLocation.defaultValue = true;
    pathFindingBasedTest.defaultValue = true;
    blackboardKey.allowedTypes.Clear();
    AddActorOrVectorFilter(blackboardKey);
    // 아무것도 관찰하지 않아 중단할 수 없다(UE).
    allowAbortLowerPriority_ = false;
    allowAbortNone_ = false;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorIsAtLocation::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    if (auto selected = context.ResolveKeySelector(blackboardKey, resolved); !selected) {
        return Created::Failure(selected.Error());
    }

    ValueOrBlackboardKeyBool navAgent = useNavAgentGoalLocation;
    ValueOrBlackboardKeyBool pathBased = pathFindingBasedTest;
    (void)navAgent.ResolveKey(context, "useNavAgentGoalLocation");
    (void)pathBased.ResolveKey(context, "pathFindingBasedTest");
    const BlackboardKeyKind kind = resolved.SelectedKeyKind();
    const bool usable = resolved.SelectedKeyId() != InvalidBlackboardKey &&
                        (kind == BlackboardKeyKind::Object || kind == BlackboardKeyKind::Vector);
    String description(context.NodeAllocator());
    auto described = usable ? bt_text::AppendSelectorName(context, resolved, description)
                            : description.TryAppend("invalid");
    if (!described) {
        return Created::Failure(described.Error());
    }

    auto made = UniquePtr<BtRuntimeIsAtLocation>::TryMake(
        context.NodeAllocator(), resolved.SelectedKeyId(), kind, acceptableRadius,
        geometricDistanceType, navAgent, pathBased, Move(description));
    if (!made) {
        return Created::Failure(made.Error());
    }

    if (auto set = made.Value()->SetParametrizedRadius(
            useParametrizedRadius, parametrizedAcceptableRadius, context.NodeAllocator());
        !set) {
        return Created::Failure(set.Error());
    }

    return Created::Success(UniquePtr<BtRuntimeNode>(Move(made.Value())));
}

BtRuntimeIsAtLocation::BtRuntimeIsAtLocation(
    BlackboardKey key, BlackboardKeyKind kind, float radius, AiDistanceType distanceType,
    const ValueOrBlackboardKeyBool& useNavAgentGoalLocation,
    const ValueOrBlackboardKeyBool& pathFindingBasedTest, String description) noexcept
    : key_(key), kind_(kind), radius_(radius), distanceType_(distanceType),
      useNavAgentGoalLocation_(useNavAgentGoalLocation),
      pathFindingBasedTest_(pathFindingBasedTest), description_(Move(description)) {
}

bool BtRuntimeIsAtLocation::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                       uint8* memory) const noexcept {
    // UE CalculateRawConditionValue.
    (void)memory;
    if (owner.AiOwner().IsNull()) {
        return false;
    }

    ObjectHandle target;
    Vec3d location = AiInvalidLocation;
    auto read = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        if (kind_ == BlackboardKeyKind::Object) {
            target = blackboard.GetValueAsObject(key_);
        } else if (kind_ == BlackboardKeyKind::Vector) {
            location = blackboard.GetValueAsVector(key_);
        }
    });
    if (!read) {
        return false;
    }

    World& world = owner.GetWorld();
    double radius = static_cast<double>(radius_);
    // provider 반경은 Pawn이 있을 때 Pawn을 주인으로 묶는다(UE — 질의 id 없음, 11.12절).
    if (useParametrizedRadius_ && parametrizedRadius_.IsDynamic()) {
        auto pawn = WithAiController(owner, [](rocks::AiController& controller) noexcept {
            return controller.PawnHandle();
        });
        if (pawn && !pawn.Value().IsNull()) {
            radius = static_cast<double>(parametrizedRadius_.Value(
                AiDataProviderBindContext{&world, pawn.Value(), EnvQueryInvalidId}));
        }
    }

    const bool pathBased = pathFindingBasedTest_.GetValue(owner);
    const bool navAgent = useNavAgentGoalLocation_.GetValue(owner);
    auto reached = WithAiController(owner, [&](rocks::AiController& controller) noexcept {
        const ObjectHandle pathFollowing = controller.PathFollowingHandle();
        if (pathFollowing.IsNull()) {
            return false;
        }

        Optional<Vec3d> goal;
        if (kind_ == BlackboardKeyKind::Object) {
            goal = bt_spatial::LiveActorLocation(world, target);
        } else if (kind_ == BlackboardKeyKind::Vector && IsValidAiLocation(location)) {
            goal = location;
        }

        if (!goal.HasValue()) {
            return false;
        }

        if (pathBased) {
            auto hit = world.With<PathFollowingComponent>(
                pathFollowing, [&](PathFollowingComponent& value) noexcept {
                    return kind_ == BlackboardKeyKind::Object
                               ? value.HasReached(target,
                                                  PathFollowingReachMode::OverlapAgentAndGoal,
                                                  radius, navAgent)
                               : value.HasReached(goal.Value(),
                                                  PathFollowingReachMode::OverlapAgent, radius);
                });
            return hit && hit.Value();
        }

        const Optional<Vec3d> pawn = bt_spatial::LiveActorLocation(world, controller.PawnHandle());
        if (!pawn.HasValue()) {
            return false;
        }

        const Vec3d a = pawn.Value();
        const Vec3d b = goal.Value();
        double distanceSquared = 0.0;
        switch (distanceType_) {
        case AiDistanceType::Distance3D:
            distanceSquared = DistanceSquared(a, b);
            break;
        case AiDistanceType::Distance2D:
            distanceSquared = math::Square(a.x - b.x) + math::Square(a.y - b.y);
            break;
        case AiDistanceType::DistanceZ:
            distanceSquared = math::Square(a.z - b.z);
            break;
        }

        return distanceSquared < math::Square(radius);
    });
    return reached && reached.Value();
}

Result<void> BtRuntimeIsAtLocation::StaticDescription(String& out) const noexcept {
    return bt_text::AppendDecoratorDescription(*this, description_.View(), out);
}

// --- BtDecoratorReachedMoveGoal ---

BtDecoratorReachedMoveGoal::BtDecoratorReachedMoveGoal(Allocator& allocator) noexcept
    : BtDecorator(allocator) {
    (void)nodeName.TryAssign("Reached move goal");
    allowAbortLowerPriority_ = false;
    allowAbortNone_ = false;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorReachedMoveGoal::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return context.MakeNode<BtRuntimeReachedMoveGoal>();
}

bool BtRuntimeReachedMoveGoal::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                          uint8* memory) const noexcept {
    (void)memory;
    if (owner.AiOwner().IsNull()) {
        return false;
    }

    World& world = owner.GetWorld();
    auto reached = WithAiController(owner, [&](rocks::AiController& controller) noexcept {
        auto done = world.With<PathFollowingComponent>(
            controller.PathFollowingHandle(),
            [](PathFollowingComponent& value) noexcept { return value.DidMoveReachGoal(); });
        return done && done.Value();
    });
    return reached && reached.Value();
}

} // namespace rocks
