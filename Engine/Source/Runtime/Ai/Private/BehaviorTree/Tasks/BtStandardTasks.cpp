#include "../../AiLog.h"
#include "../../Blackboard/BlackboardKeyRules.h"
#include "../Values/ValueOrBlackboardKeyRules.h"
#include "BtRuntimeFinishWithResult.h"
#include "BtRuntimeSetKeyValue.h"
#include "BtRuntimeWait.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.generated.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Tasks/BtTaskFinishWithResult.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueBool.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueClass.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueEnum.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueFloat.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueInt.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueName.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueObject.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueRotator.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueString.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueStruct.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueVector.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWait.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWaitBlackboardTime.h>
#include <Core/Move.h>
#include <Core/Math/RandomStream.h>

// AI4a 표준 task다(UE BTTask_FinishWithResult·_Wait·_WaitBlackboardTime·_SetKeyValue* —
// Docs/Design/AiRuntime 8.5절).
namespace rocks {

namespace {

// BtNodeResult 열거자 수다(범위 검사).
constexpr uint8 BtNodeResultCount = 4;

// Wait 실행 노드를 만든다: 두 값 key를 풀고 "{wait} s" 또는 "{wait} s +- {deviation} s" 설명을
// 만든다(UE UBTTask_Wait::GetStaticDescription).
Result<UniquePtr<BtRuntimeNode>>
CreateWaitNode(BtBuildContext& context, const ValueOrBlackboardKeyFloat& waitTime,
               const ValueOrBlackboardKeyFloat& randomDeviation) noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    ValueOrBlackboardKeyFloat wait = waitTime;
    ValueOrBlackboardKeyFloat deviation = randomDeviation;
    (void)wait.ResolveKey(context, "waitTime");
    (void)deviation.ResolveKey(context, "randomDeviation");
    String description(context.NodeAllocator());
    auto described = wait.Describe(context, description);
    if (described) {
        described = description.TryAppend(" s");
    }

    if (described && deviation.IsBoundOrNonZero()) {
        described = description.TryAppend(" +- ");
        if (described) {
            described = deviation.Describe(context, description);
        }

        if (described) {
            described = description.TryAppend(" s");
        }
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeWait>(wait, deviation, Move(description));
}

// 선택자를 복사하고 허용 종류를 kind 하나로 바꾼다(UE PostLoad의 AddXFilter(BaseClass·EnumType·
// StructType) — 에셋 생성자 filter는 형식 0으로 만들어지므로 만들 때 에셋 형식으로 다시 단다).
Result<void> RetypeTaskSelector(const BlackboardKeySelector& source, BlackboardKeyKind kind,
                                const Guid& type, BlackboardKeySelector& out) noexcept {
    auto copied = out.TryCopyFrom(source);
    if (!copied) {
        return copied;
    }

    out.allowedTypes.Clear();
    switch (kind) {
    case BlackboardKeyKind::Object:
        return out.AddObjectFilter(type);
    case BlackboardKeyKind::Class:
        return out.AddClassFilter(type);
    case BlackboardKeyKind::Enum:
        return out.AddEnumFilter(type);
    case BlackboardKeyKind::Struct:
        return out.AddStructFilter(type);
    default:
        break;
    }

    return Result<void>::Success();
}

// SetKeyValue 실행 노드를 만든다: key를 풀고, 값 key를 풀고, "Setting {key} to {value}" 설명을
// 만든다(UE InitializeFromAsset·GetStaticDescription).
template <class ValueOrKey>
Result<UniquePtr<BtRuntimeNode>> CreateSetKeyValueNode(BtBuildContext& context,
                                                       const BlackboardKeySelector& selector,
                                                       ValueOrKey&& value) noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    auto selected = context.ResolveKeySelector(selector, resolved);
    if (!selected) {
        return Created::Failure(selected.Error());
    }

    (void)value.ResolveKey(context, "value");
    String description(context.NodeAllocator());
    auto described = description.TryAppend("Setting ");
    if (described) {
        described = blackboard::AppendNameText(context.Assets().Names(), resolved.selectedKeyName,
                                               description);
    }

    if (described) {
        described = description.TryAppend(" to ");
    }

    if (described) {
        described = value.Describe(context, description);
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeSetKeyValue<ValueOrKey>>(resolved.SelectedKeyId(), Move(value),
                                                              Move(description));
}

// 형식이 있는 SetKeyValue(Object·Class·Enum·Struct)의 선택자를 다시 달고 만든다.
template <class ValueOrKey>
Result<UniquePtr<BtRuntimeNode>>
CreateTypedSetKeyValueNode(BtBuildContext& context, const BlackboardKeySelector& selector,
                           BlackboardKeyKind kind, const Guid& type, ValueOrKey&& value) noexcept {
    BlackboardKeySelector retyped(context.NodeAllocator());
    auto filtered = RetypeTaskSelector(selector, kind, type, retyped);
    if (!filtered) {
        return Result<UniquePtr<BtRuntimeNode>>::Failure(filtered.Error());
    }

    return CreateSetKeyValueNode(context, retyped, Move(value));
}

} // namespace

// --- BtTaskFinishWithResult ---

BtRuntimeFinishWithResult::BtRuntimeFinishWithResult(const ValueOrBlackboardKeyEnum& result,
                                                     String description) noexcept
    : result_(result), description_(Move(description)) {
}

BtNodeResult BtRuntimeFinishWithResult::ExecuteTask(BehaviorTreeComponent& owner,
                                                    uint8* memory) const noexcept {
    (void)memory;
    const uint8 value = result_.GetValue(owner);
    if (value >= BtNodeResultCount) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) task ({Node}) result value {Value} is not a node "
                   "result; using Failed",
                   OwnerTemplate().AssetName(), NodeName(), static_cast<int32>(value));
        return BtNodeResult::Failed;
    }

    return static_cast<BtNodeResult>(value);
}

Result<void> BtRuntimeFinishWithResult::StaticDescription(String& out) const noexcept {
    // UE "%s %s"(Super·결과).
    auto base = BtRuntimeNode::StaticDescription(out);
    if (!base) {
        return base;
    }

    auto separated = out.TryAppend(" ");
    if (!separated) {
        return separated;
    }

    return out.TryAppend(description_.View());
}

BtTaskFinishWithResult::BtTaskFinishWithResult(Allocator& allocator) noexcept
    : BtTaskNode(allocator) {
    (void)nodeName.TryAssign("FinishWithResult");
    result.enumType = TypeIdOf<BtNodeResult>();
    result.defaultValue = static_cast<uint8>(BtNodeResult::Succeeded);
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskFinishWithResult::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    ValueOrBlackboardKeyEnum value = result;
    (void)value.ResolveKey(context, "result");
    String description(context.NodeAllocator());
    auto described = value.Describe(context, description);
    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeFinishWithResult>(value, Move(description));
}

// --- BtTaskWait·BtTaskWaitBlackboardTime ---

BtRuntimeWait::BtRuntimeWait(const ValueOrBlackboardKeyFloat& waitTime,
                             const ValueOrBlackboardKeyFloat& randomDeviation,
                             String description) noexcept
    : waitTime_(waitTime), randomDeviation_(randomDeviation), description_(Move(description)) {
    tickIntervals_ = true;
    notifyTick_ = true;
}

BtNodeResult BtRuntimeWait::ExecuteTask(BehaviorTreeComponent& owner,
                                        uint8* memory) const noexcept {
    const float wait = waitTime_.GetValue(owner);
    const float deviation = randomDeviation_.GetValue(owner);
    const float low = wait - deviation > 0.0f ? wait - deviation : 0.0f;
    const float high = wait + deviation;
    // UE FRandRange(Max(0, Wait - Deviation), Wait + Deviation). 범위가 비면 아래 끝이다.
    const float remaining = low < high ? owner.Random().NextFloatInRange(low, high) : low;
    SetNextTickTime(memory, remaining);
    return BtNodeResult::InProgress;
}

void BtRuntimeWait::TickTask(BehaviorTreeComponent& owner, uint8* memory,
                             float deltaSeconds) const noexcept {
    (void)memory;
    (void)deltaSeconds;
    // tick 간격이 기다림이 끝날 때만 깨운다(UE).
    FinishLatentTask(owner, BtNodeResult::Succeeded);
}

Result<void> BtRuntimeWait::StaticDescription(String& out) const noexcept {
    auto base = BtRuntimeNode::StaticDescription(out);
    if (!base) {
        return base;
    }

    auto separated = out.TryAppend(": ");
    if (!separated) {
        return separated;
    }

    return out.TryAppend(description_.View());
}

Result<void> BtRuntimeWait::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                  const uint8* memory, String& out) const noexcept {
    (void)owner;
    const float remaining = NextTickRemainingTime(const_cast<uint8*>(memory));
    if (remaining == 0.0f) {
        return Result<void>::Success();
    }

    return value_or_key::AppendFormatted(out, "remaining: {}s", remaining);
}

BtTaskWait::BtTaskWait(Allocator& allocator) noexcept : BtTaskNode(allocator) {
    (void)nodeName.TryAssign("Wait");
    waitTime.defaultValue = 5.0f;
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskWait::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return CreateWaitNode(context, waitTime, randomDeviation);
}

BtTaskWaitBlackboardTime::BtTaskWaitBlackboardTime(Allocator& allocator) noexcept
    : BtTaskWait(allocator), blackboardKey(allocator) {
    (void)nodeName.TryAssign("Wait Blackboard Time");
    (void)blackboardKey.AddFloatFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskWaitBlackboardTime::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    auto selected = context.ResolveKeySelector(blackboardKey, resolved);
    if (!selected) {
        return Created::Failure(selected.Error());
    }

    // UE InitializeFromAsset: blackboard가 있으면 WaitTime key를 선택자 이름으로, 없으면 WaitTime을
    // 기본값(0초)으로 되돌린다.
    ValueOrBlackboardKeyFloat wait;
    if (context.Blackboard() != nullptr) {
        wait = waitTime;
        wait.key = resolved.selectedKeyName;
    }

    return CreateWaitNode(context, wait, randomDeviation);
}

// --- BtTaskSetKeyValue* ---

BtTaskSetKeyValueBool::BtTaskSetKeyValueBool(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Bool Key");
    (void)blackboardKey.AddBoolFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueBool::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return CreateSetKeyValueNode(context, blackboardKey, ValueOrBlackboardKeyBool(value));
}

BtTaskSetKeyValueInt::BtTaskSetKeyValueInt(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Int Key");
    (void)blackboardKey.AddIntFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueInt::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return CreateSetKeyValueNode(context, blackboardKey, ValueOrBlackboardKeyInt(value));
}

BtTaskSetKeyValueFloat::BtTaskSetKeyValueFloat(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Float Key");
    (void)blackboardKey.AddFloatFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueFloat::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return CreateSetKeyValueNode(context, blackboardKey, ValueOrBlackboardKeyFloat(value));
}

BtTaskSetKeyValueEnum::BtTaskSetKeyValueEnum(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Enum Key");
    // UE: 좋은 기본 enum이 없어 filter 없이 None을 허용한다(아무 key에나 묶이지 않게).
    blackboardKey.AllowNoneAsValue(true);
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueEnum::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    ValueOrBlackboardKeyEnum copy = value;
    if (enumType == Guid{}) {
        return CreateSetKeyValueNode(context, blackboardKey, Move(copy));
    }

    copy.enumType = enumType;
    return CreateTypedSetKeyValueNode(context, blackboardKey, BlackboardKeyKind::Enum, enumType,
                                      Move(copy));
}

BtTaskSetKeyValueName::BtTaskSetKeyValueName(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Name Key");
    (void)blackboardKey.AddNameFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueName::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return CreateSetKeyValueNode(context, blackboardKey, ValueOrBlackboardKeyName(value));
}

BtTaskSetKeyValueString::BtTaskSetKeyValueString(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator), value(allocator) {
    (void)nodeName.TryAssign("Set String Key");
    (void)blackboardKey.AddStringFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueString::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    ValueOrBlackboardKeyString copy(context.NodeAllocator());
    auto copied = copy.TryCopyFrom(value);
    if (!copied) {
        return Result<UniquePtr<BtRuntimeNode>>::Failure(copied.Error());
    }

    return CreateSetKeyValueNode(context, blackboardKey, Move(copy));
}

BtTaskSetKeyValueVector::BtTaskSetKeyValueVector(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Vector Key");
    (void)blackboardKey.AddVectorFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueVector::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return CreateSetKeyValueNode(context, blackboardKey, ValueOrBlackboardKeyVector(value));
}

BtTaskSetKeyValueRotator::BtTaskSetKeyValueRotator(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Rotator Key");
    (void)blackboardKey.AddRotatorFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueRotator::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return CreateSetKeyValueNode(context, blackboardKey, ValueOrBlackboardKeyRotator(value));
}

BtTaskSetKeyValueObject::BtTaskSetKeyValueObject(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Object Key");
    (void)blackboardKey.AddObjectFilter(Guid{});
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueObject::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    ValueOrBlackboardKeyObject copy = value;
    copy.baseClass = baseClass;
    return CreateTypedSetKeyValueNode(context, blackboardKey, BlackboardKeyKind::Object, baseClass,
                                      Move(copy));
}

BtTaskSetKeyValueClass::BtTaskSetKeyValueClass(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Class Key");
    (void)blackboardKey.AddClassFilter(Guid{});
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueClass::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    ValueOrBlackboardKeyClass copy = value;
    copy.baseClass = baseClass;
    return CreateTypedSetKeyValueNode(context, blackboardKey, BlackboardKeyKind::Class, baseClass,
                                      Move(copy));
}

BtTaskSetKeyValueStruct::BtTaskSetKeyValueStruct(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Set Struct Key");
    // UE: 좋은 기본 struct 형식이 없어 filter 없이 None을 허용한다.
    blackboardKey.AllowNoneAsValue(true);
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskSetKeyValueStruct::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    ValueOrBlackboardKeyStruct copy;
    auto copied = copy.TryCopyFrom(value, context.NodeAllocator());
    if (!copied) {
        return Result<UniquePtr<BtRuntimeNode>>::Failure(copied.Error());
    }

    const Guid structType = copy.StructType();
    if (structType == Guid{}) {
        return CreateSetKeyValueNode(context, blackboardKey, Move(copy));
    }

    return CreateTypedSetKeyValueNode(context, blackboardKey, BlackboardKeyKind::Struct, structType,
                                      Move(copy));
}

} // namespace rocks
