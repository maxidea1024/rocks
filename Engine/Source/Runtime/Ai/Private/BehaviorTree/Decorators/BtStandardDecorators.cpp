#include "../../AiLog.h"
#include "../../Blackboard/BlackboardKeyRules.h"
#include "../Values/ValueOrBlackboardKeyRules.h"
#include "BtRuntimeBlackboardCondition.h"
#include "BtRuntimeCompareBlackboardEntries.h"
#include "BtRuntimeConditionalLoop.h"
#include "BtRuntimeCooldown.h"
#include "BtRuntimeForceSuccess.h"
#include "BtRuntimeIsBlackboardEntryOfClass.h"
#include "BtRuntimeLoop.h"
#include "BtRuntimeLoopUntil.h"
#include "BtRuntimeTimeLimit.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.generated.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboard.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCompareBlackboardEntries.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorConditionalLoop.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCooldown.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorForceSuccess.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorIsBlackboardEntryOfClass.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorLoop.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorLoopUntil.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorTimeLimit.h>
#include <Ai/BehaviorTree/Runtime/BtCompositeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Object/Object.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <World/World.h>

// AI4a 표준 decorator다(UE BTDecorator_Blackboard·_CompareBBEntries·_ConditionalLoop·_Cooldown·
// _ForceSuccess·_IsBBEntryOfClass·_Loop·_LoopUntil·_TimeLimit — Docs/Design/AiRuntime 8.4절).
namespace rocks {

namespace {

// 결과 이름이다(UE DescribeNodeResult).
constexpr StringView BtFailedResultName = "Failed";

// UE UE_KINDA_SMALL_NUMBER다(TimeLimit Tick 검사).
constexpr float BtKindaSmallNumber = 1.e-4f;

double BtDecoratorNow(const BehaviorTreeComponent& owner) noexcept {
    return owner.GetWorld().Clock().GameTimeSeconds();
}

// 기반 설명(클래스 이름) 뒤에 `: {description}`을 붙인다(UE "%s: %s" Super::GetStaticDescription).
Result<void> AppendDecoratorDescription(const BtRuntimeNode& node, StringView description,
                                        String& out) noexcept {
    auto base = node.BtRuntimeNode::StaticDescription(out);
    if (!base) {
        return base;
    }

    auto separated = out.TryAppend(": ");
    if (!separated) {
        return separated;
    }

    return out.TryAppend(description);
}

// 글자 조각들을 차례로 out 끝에 붙인다(첫 실패에서 멈춘다).
template <class... Parts>
Result<void> AppendDecoratorTexts(String& out, const Parts&... parts) noexcept {
    Result<void> appended = Result<void>::Success();
    ((appended ? static_cast<void>(appended = out.TryAppend(StringView(parts)))
               : static_cast<void>(0)),
     ...);
    return appended;
}

// 선택자 key 이름 글자를 out 끝에 붙인다(UE SelectedKeyName.ToString()).
Result<void> AppendSelectorName(const BtBuildContext& context,
                                const BlackboardKeySelector& selector, String& out) noexcept {
    return blackboard::AppendNameText(context.Assets().Names(), selector.selectedKeyName, out);
}

StringView BasicOperationText(BasicKeyOperation operation) noexcept {
    return operation == BasicKeyOperation::Set ? StringView("Is Set") : StringView("Is Not Set");
}

StringView ArithmeticOperationText(ArithmeticKeyOperation operation) noexcept {
    switch (operation) {
    case ArithmeticKeyOperation::Equal:
        return "Is Equal To";
    case ArithmeticKeyOperation::NotEqual:
        return "Is Not Equal To";
    case ArithmeticKeyOperation::Less:
        return "Is Less Than";
    case ArithmeticKeyOperation::LessOrEqual:
        return "Is Less Than Or Equal To";
    case ArithmeticKeyOperation::Greater:
        return "Is Greater Than";
    case ArithmeticKeyOperation::GreaterOrEqual:
        return "Is Greater Than Or Equal To";
    }

    return "Unknown";
}

StringView TextOperationText(TextKeyOperation operation) noexcept {
    switch (operation) {
    case TextKeyOperation::Equal:
        return "Is Equal To";
    case TextKeyOperation::NotEqual:
        return "Is Not Equal To";
    case TextKeyOperation::Contain:
        return "Contains";
    case TextKeyOperation::NotContain:
        return "Not Contains";
    }

    return "Unknown";
}

// 푼 key의 종류 설정이다(트리 blackboard가 없거나 번호가 무효면 null).
const BlackboardKeyType* ResolvedKeyType(const BtBuildContext& context,
                                         BlackboardKey key) noexcept {
    const BlackboardLayout* layout = context.Blackboard();
    if (layout == nullptr || key == InvalidBlackboardKey) {
        return nullptr;
    }

    return layout->KeyType(key);
}

// 수를 out 끝에 붙인다(UE FString::SanitizeFloat 대응 — 짧은 표기).
Result<void> AppendSeconds(String& out, double seconds) noexcept {
    return value_or_key::AppendFormatted(out, "{}", seconds);
}

} // namespace

// --- BtRuntimeBlackboardCondition ---

BtRuntimeBlackboardCondition::BtRuntimeBlackboardCondition(
    BlackboardKey key, const BtBlackboardConditionSettings& settings, String text,
    String description) noexcept
    : BtRuntimeBlackboardDecorator(key), settings_(settings), text_(Move(text)),
      description_(Move(description)) {
}

bool BtRuntimeBlackboardCondition::EvaluateOnBlackboard(
    const BlackboardComponent& blackboard) const noexcept {
    if (key_ == InvalidBlackboardKey) {
        return false;
    }

    switch (blackboard.KeyTestOperation(key_)) {
    case BlackboardKeyOperation::Basic:
        return blackboard.TestBasicOperation(key_, settings_.basicOperation);
    case BlackboardKeyOperation::Arithmetic:
        return blackboard.TestArithmeticOperation(key_, settings_.arithmeticOperation,
                                                  settings_.intValue, settings_.floatValue);
    case BlackboardKeyOperation::Text:
        return blackboard.TestTextOperation(key_, settings_.textOperation, text_.View());
    }

    return false;
}

bool BtRuntimeBlackboardCondition::EvaluateOwner(
    const BehaviorTreeComponent& owner) const noexcept {
    bool passed = false;
    (void)owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        passed = EvaluateOnBlackboard(blackboard);
    });
    return passed;
}

bool BtRuntimeBlackboardCondition::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                              uint8* memory) const noexcept {
    (void)memory;
    return EvaluateOwner(owner);
}

BlackboardNotificationResult
BtRuntimeBlackboardCondition::OnBlackboardKeyValueChange(BehaviorTreeComponent& owner,
                                                         BlackboardKey changed) const noexcept {
    if (changed == key_) {
        ConditionalFlowAbort(owner, settings_.notifyObserver == BtBlackboardRestart::ValueChange
                                        ? BtDecoratorAbortRequest::ConditionPassing
                                        : BtDecoratorAbortRequest::ConditionResultChanged);
    }

    return BlackboardNotificationResult::ContinueObserving;
}

Result<void> BtRuntimeBlackboardCondition::StaticDescription(String& out) const noexcept {
    return AppendDecoratorDescription(*this, description_.View(), out);
}

Result<void> BtRuntimeBlackboardCondition::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                                 const uint8* memory,
                                                                 String& out) const noexcept {
    (void)memory;
    auto prefixed = out.TryAppend("value: ");
    if (!prefixed) {
        return prefixed;
    }

    bool passed = false;
    Result<void> described = Result<void>::Success();
    (void)owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        described = blackboard.DescribeKeyValue(key_, BlackboardDescription::OnlyValue, out);
        passed = EvaluateOnBlackboard(blackboard);
    });
    if (!described) {
        return described;
    }

    return out.TryAppend(passed ? " (pass)" : " (fail)");
}

// --- BtRuntimeConditionalLoop ---

BtRuntimeConditionalLoop::BtRuntimeConditionalLoop(BlackboardKey key,
                                                   const BtBlackboardConditionSettings& settings,
                                                   String text, String description) noexcept
    : BtRuntimeBlackboardCondition(key, settings, Move(text), Move(description)) {
    notifyDeactivation_ = true;
}

void BtRuntimeConditionalLoop::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                                BtMemoryInit reason) const noexcept {
    (void)owner;
    (void)BtNodeMemory<Memory>::Initialize(memory, reason);
}

bool BtRuntimeConditionalLoop::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                          uint8* memory) const noexcept {
    (void)owner;
    (void)memory;
    return true;
}

BlackboardNotificationResult
BtRuntimeConditionalLoop::OnBlackboardKeyValueChange(BehaviorTreeComponent& owner,
                                                     BlackboardKey changed) const noexcept {
    (void)owner;
    (void)changed;
    return BlackboardNotificationResult::RemoveObserver;
}

void BtRuntimeConditionalLoop::OnNodeDeactivation(BtSearchData& search,
                                                  BtNodeResult result) const noexcept {
    Memory& memory = BtNodeMemory<Memory>::Get(search.NodeMemory(*this));
    if (memory.searchId == search.searchId) {
        return;
    }

    memory.searchId = search.searchId;
    if (result == BtNodeResult::Aborted) {
        return;
    }

    const BtRuntimeComposite* parent = ParentNode();
    if (parent != nullptr && EvaluateOwner(search.Owner()) != InverseCondition()) {
        parent->SetChildOverride(search, ChildIndex());
    }
}

// --- BtDecoratorBlackboard·BtDecoratorConditionalLoop ---

BtDecoratorBlackboard::BtDecoratorBlackboard(Allocator& allocator) noexcept
    : BtDecoratorBlackboardBase(allocator), stringValue(allocator) {
    (void)nodeName.TryAssign("Blackboard Based Condition");
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorBlackboard::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return CreateConditionNode(context, false);
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorBlackboard::CreateConditionNode(BtBuildContext& context,
                                           bool conditionalLoop) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    auto selected = context.ResolveKeySelector(blackboardKey, resolved);
    if (!selected) {
        return Created::Failure(selected.Error());
    }

    BtBlackboardConditionSettings settings;
    settings.basicOperation = basicOperation;
    settings.arithmeticOperation = arithmeticOperation;
    settings.textOperation = textOperation;
    settings.intValue = intValue;
    settings.floatValue = floatValue;
    settings.notifyObserver = notifyObserver;

    String text(context.NodeAllocator());
    auto copied = text.TryAssign(stringValue.View());
    if (!copied) {
        return Created::Failure(copied.Error());
    }

    const BlackboardKeyType* type = ResolvedKeyType(context, resolved.SelectedKeyId());
    // Enum key면 stringValue(열거자 C++ 이름)로 intValue를 정한다(UE RefreshEnumBasedDecorator).
    if (type != nullptr && type->kind == BlackboardKeyKind::Enum && !stringValue.IsEmpty()) {
        int64 value = 0;
        if (blackboard::FindEnumeratorValue(&context.Types(), type->enumType, stringValue.View(),
                                            value)) {
            settings.intValue = static_cast<int32>(value);
        } else {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Tree}) decorator ({Node}) compares enum key with unknown "
                         "enumerator ({Name}); using -1",
                         context.TreeName(), context.NodeName(), stringValue.View());
            settings.intValue = -1;
        }
    }

    // UE BuildDescription.
    String description(context.NodeAllocator());
    Result<void> described = Result<void>::Success();
    if (type == nullptr) {
        described = description.TryAppend("invalid");
    } else {
        described = AppendSelectorName(context, resolved, description);
        const blackboard::ValueContext values{nullptr, &context.Types(), context.Assets().Names(),
                                              nullptr};
        if (described) {
            switch (blackboard::TestOperation(type->kind)) {
            case BlackboardKeyOperation::Basic:
                described =
                    AppendDecoratorTexts(description, " is ", BasicOperationText(basicOperation));
                break;
            case BlackboardKeyOperation::Arithmetic:
                described = AppendDecoratorTexts(description, " ",
                                                 ArithmeticOperationText(arithmeticOperation), " ");
                if (described) {
                    described = blackboard::AppendArithmeticParamDescription(
                        *type, settings.intValue, floatValue, values, description);
                }

                break;
            case BlackboardKeyOperation::Text:
                described = AppendDecoratorTexts(description, " ", TextOperationText(textOperation),
                                                 " [", stringValue.View(), "]");
                break;
            }
        }
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    if (conditionalLoop) {
        return context.MakeNode<BtRuntimeConditionalLoop>(resolved.SelectedKeyId(), settings,
                                                          Move(text), Move(description));
    }

    return context.MakeNode<BtRuntimeBlackboardCondition>(resolved.SelectedKeyId(), settings,
                                                          Move(text), Move(description));
}

BtDecoratorConditionalLoop::BtDecoratorConditionalLoop(Allocator& allocator) noexcept
    : BtDecoratorBlackboard(allocator) {
    (void)nodeName.TryAssign("Conditional Loop");
    allowAbortNone_ = false;
    allowAbortLowerPriority_ = false;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorConditionalLoop::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return CreateConditionNode(context, true);
}

// --- BtRuntimeCompareBlackboardEntries ---

BtRuntimeCompareBlackboardEntries::BtRuntimeCompareBlackboardEntries(
    BlackboardKey keyA, BlackboardKey keyB, bool sameKind, BtBlackboardEntryComparison operation,
    String description) noexcept
    : BtRuntimeBlackboardDecorator(keyA, keyB), description_(Move(description)),
      operation_(operation), sameKind_(sameKind) {
}

bool BtRuntimeCompareBlackboardEntries::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                                   uint8* memory) const noexcept {
    (void)memory;
    if (!sameKind_) {
        return false;
    }

    bool passed = false;
    (void)owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        const bool equal =
            blackboard.CompareKeyValues(key_, secondKey_) == BlackboardCompare::Equal;
        passed = equal == (operation_ == BtBlackboardEntryComparison::Equal);
    });
    return passed;
}

Result<void> BtRuntimeCompareBlackboardEntries::StaticDescription(String& out) const noexcept {
    return AppendDecoratorDescription(*this, description_.View(), out);
}

BtDecoratorCompareBlackboardEntries::BtDecoratorCompareBlackboardEntries(
    Allocator& allocator) noexcept
    : BtDecorator(allocator), blackboardKeyA(allocator), blackboardKeyB(allocator) {
    (void)nodeName.TryAssign("Compare Blackboard entries");
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorCompareBlackboardEntries::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolvedA(context.NodeAllocator());
    BlackboardKeySelector resolvedB(context.NodeAllocator());
    auto selectedA = context.ResolveKeySelector(blackboardKeyA, resolvedA);
    if (!selectedA) {
        return Created::Failure(selectedA.Error());
    }

    auto selectedB = context.ResolveKeySelector(blackboardKeyB, resolvedB);
    if (!selectedB) {
        return Created::Failure(selectedB.Error());
    }

    // UE: SelectedKeyType이 다르면 거짓이다(둘 다 못 풀었으면 같다).
    const BlackboardKeyType* typeA = ResolvedKeyType(context, resolvedA.SelectedKeyId());
    const BlackboardKeyType* typeB = ResolvedKeyType(context, resolvedB.SelectedKeyId());
    const bool sameKind = (typeA == nullptr) == (typeB == nullptr) &&
                          (typeA == nullptr || typeA->kind == typeB->kind);

    String description(context.NodeAllocator());
    auto described = AppendSelectorName(context, resolvedA, description);
    if (described) {
        described = description.TryAppend(" and ");
    }

    if (described) {
        described = AppendSelectorName(context, resolvedB, description);
    }

    if (described) {
        described = AppendDecoratorTexts(description, "\ncontain ",
                                         operation == BtBlackboardEntryComparison::Equal
                                             ? StringView("EQUAL")
                                             : StringView("NOT EQUAL"),
                                         " values");
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeCompareBlackboardEntries>(resolvedA.SelectedKeyId(),
                                                               resolvedB.SelectedKeyId(), sameKind,
                                                               operation, Move(description));
}

// --- BtRuntimeCooldown ---

BtRuntimeCooldown::BtRuntimeCooldown(const ValueOrBlackboardKeyFloat& coolDownTime, bool tick,
                                     String description) noexcept
    : coolDownTime_(coolDownTime), description_(Move(description)) {
    notifyDeactivation_ = true;
    notifyTick_ = tick;
}

void BtRuntimeCooldown::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                         BtMemoryInit reason) const noexcept {
    (void)owner;
    Memory& cooldown = BtNodeMemory<Memory>::Initialize(memory, reason);
    if (reason == BtMemoryInit::Initialize) {
        cooldown.lastUseTimestamp = NumericLimits<double>::Lowest();
    }

    cooldown.requestedRestart = false;
}

bool BtRuntimeCooldown::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                   uint8* memory) const noexcept {
    const Memory& cooldown = BtNodeMemory<Memory>::Get(memory);
    const double recalcTime = BtDecoratorNow(owner) - coolDownTime_.GetValue(owner);
    return recalcTime >= cooldown.lastUseTimestamp;
}

void BtRuntimeCooldown::OnNodeDeactivation(BtSearchData& search,
                                           BtNodeResult result) const noexcept {
    (void)result;
    Memory& cooldown = BtNodeMemory<Memory>::Get(search.NodeMemory(*this));
    cooldown.lastUseTimestamp = BtDecoratorNow(search.Owner());
    cooldown.requestedRestart = false;
}

void BtRuntimeCooldown::TickNode(BehaviorTreeComponent& owner, uint8* memory,
                                 float deltaSeconds) const noexcept {
    (void)deltaSeconds;
    Memory& cooldown = BtNodeMemory<Memory>::Get(memory);
    if (cooldown.requestedRestart) {
        return;
    }

    const double recalcTime = BtDecoratorNow(owner) - coolDownTime_.GetValue(owner);
    if (recalcTime >= cooldown.lastUseTimestamp) {
        cooldown.requestedRestart = true;
        owner.RequestBranchEvaluation(*this);
    }
}

Result<void> BtRuntimeCooldown::StaticDescription(String& out) const noexcept {
    return AppendDecoratorDescription(*this, description_.View(), out);
}

Result<void> BtRuntimeCooldown::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                      const uint8* memory,
                                                      String& out) const noexcept {
    const Memory& cooldown = BtNodeMemory<Memory>::Get(memory);
    const double timePassed = BtDecoratorNow(owner) - cooldown.lastUseTimestamp;
    const double coolDown = coolDownTime_.GetValue(owner);
    if (!(timePassed < coolDown)) {
        return Result<void>::Success();
    }

    auto prefixed =
        out.TryAppend(FlowAbortMode() == BtFlowAbortMode::None ? "unlock in " : "restart in ");
    if (!prefixed) {
        return prefixed;
    }

    auto seconds = AppendSeconds(out, coolDown - timePassed);
    if (!seconds) {
        return seconds;
    }

    return out.TryAppend("s");
}

BtDecoratorCooldown::BtDecoratorCooldown(Allocator& allocator) noexcept : BtDecorator(allocator) {
    (void)nodeName.TryAssign("Cooldown");
    coolDownTime.defaultValue = 5.0f;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorCooldown::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    ValueOrBlackboardKeyFloat time = coolDownTime;
    (void)time.ResolveKey(context, "coolDownTime");
    String description(context.NodeAllocator());
    auto described = description.TryAppend("lock for ");
    if (described) {
        described = time.Describe(context, description);
    }

    if (described) {
        described =
            AppendDecoratorTexts(description, " s after execution and return ", BtFailedResultName);
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    // UE PostLoad: bNotifyTick = FlowAbortMode != None(에셋 값 — 만들기 고침 전).
    return context.MakeNode<BtRuntimeCooldown>(time, flowAbortMode != BtFlowAbortMode::None,
                                               Move(description));
}

// --- BtRuntimeForceSuccess ---

BtRuntimeForceSuccess::BtRuntimeForceSuccess() noexcept {
    notifyProcessed_ = true;
}

void BtRuntimeForceSuccess::OnNodeProcessed(BtSearchData& search,
                                            BtNodeResult& result) const noexcept {
    bool canForceSuccess = true;
    if (!search.searchInProgress) {
        const uint16 instanceIndex = search.Owner().ActiveInstanceIndex();
        const BtExecutionIndex parent = Parent() != InvalidBtExecutionIndex ? Parent() : 0;
        const BtRuntimeNode* myNode = MyNode();
        const BtNodeIndex parentIndex{instanceIndex, parent};
        const BtNodeIndex myIndex{instanceIndex, myNode != nullptr ? myNode->ExecutionIndex()
                                                                   : BtExecutionIndex{0}};
        canForceSuccess = search.searchRootNode == parentIndex || search.searchRootNode == myIndex;
    }

    if (!canForceSuccess) {
        return;
    }

    if (result == BtNodeResult::Aborted) {
        // UE checkf("Should never change a result set to 'Aborted'").
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) decorator ({Node}) was asked to force an aborted "
                   "result",
                   OwnerTemplate().AssetName(), NodeName());
        return;
    }

    result = BtNodeResult::Succeeded;
}

BtDecoratorForceSuccess::BtDecoratorForceSuccess(Allocator& allocator) noexcept
    : BtDecorator(allocator) {
    (void)nodeName.TryAssign("Force Success");
    allowAbortNone_ = false;
    allowAbortLowerPriority_ = false;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorForceSuccess::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    return context.MakeNode<BtRuntimeForceSuccess>();
}

// --- BtRuntimeIsBlackboardEntryOfClass ---

BtRuntimeIsBlackboardEntryOfClass::BtRuntimeIsBlackboardEntryOfClass(
    BlackboardKey key, const ValueOrBlackboardKeyClass& testClass, String description) noexcept
    : BtRuntimeBlackboardDecorator(key), testClass_(testClass), description_(Move(description)) {
}

bool BtRuntimeIsBlackboardEntryOfClass::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                                   uint8* memory) const noexcept {
    (void)memory;
    ObjectHandle object;
    Guid testClass;
    (void)owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        object = blackboard.GetValueAsObject(key_);
        testClass = testClass_.GetValue(&blackboard);
    });
    // UE: KeyValue != nullptr && KeyValue->GetClass()->IsChildOf(TestClass)(null 클래스는 거짓).
    if (object.IsNull() || testClass == Guid{}) {
        return false;
    }

    auto derived = owner.GetWorld().With<Object>(
        object, [&](Object& value) noexcept { return value.GetType().IsA(testClass); });
    return derived && derived.Value();
}

BlackboardNotificationResult BtRuntimeIsBlackboardEntryOfClass::OnBlackboardKeyValueChange(
    BehaviorTreeComponent& owner, BlackboardKey changed) const noexcept {
    if (changed == key_ && CalculateRawConditionValue(owner, nullptr) != InverseCondition()) {
        owner.RequestBranchEvaluation(*this);
    }

    return BlackboardNotificationResult::ContinueObserving;
}

Result<void> BtRuntimeIsBlackboardEntryOfClass::StaticDescription(String& out) const noexcept {
    return out.TryAppend(description_.View());
}

Result<void> BtRuntimeIsBlackboardEntryOfClass::DescribeRuntimeValues(
    const BehaviorTreeComponent& owner, const uint8* memory, String& out) const noexcept {
    (void)owner;
    (void)memory;
    return out.TryAppend(description_.View());
}

BtDecoratorIsBlackboardEntryOfClass::BtDecoratorIsBlackboardEntryOfClass(
    Allocator& allocator) noexcept
    : BtDecoratorBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Is BlackBoard value of given Class");
    (void)blackboardKey.AddObjectFilter(Guid{});
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorIsBlackboardEntryOfClass::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    auto selected = context.ResolveKeySelector(blackboardKey, resolved);
    if (!selected) {
        return Created::Failure(selected.Error());
    }

    ValueOrBlackboardKeyClass test = testClass;
    (void)test.ResolveKey(context, "testClass");
    const BlackboardKeyType* type = ResolvedKeyType(context, resolved.SelectedKeyId());
    String description(context.NodeAllocator());
    Result<void> described = Result<void>::Success();
    if (type == nullptr || type->kind != BlackboardKeyKind::Object) {
        described = description.TryAppend("invalid");
    } else {
        described = description.TryAppend("Check if ");
        if (described) {
            described = AppendSelectorName(context, resolved, description);
        }

        if (described) {
            described = description.TryAppend(" is of class ");
        }

        if (described) {
            described = test.Describe(context, description);
        }
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeIsBlackboardEntryOfClass>(resolved.SelectedKeyId(), test,
                                                               Move(description));
}

// --- BtRuntimeLoop ---

BtRuntimeLoop::BtRuntimeLoop(const ValueOrBlackboardKeyInt& numLoops, bool infiniteLoop,
                             const ValueOrBlackboardKeyFloat& infiniteLoopTimeoutTime,
                             String description) noexcept
    : numLoops_(numLoops), infiniteLoopTimeoutTime_(infiniteLoopTimeoutTime),
      description_(Move(description)), infiniteLoop_(infiniteLoop) {
    notifyActivation_ = true;
}

void BtRuntimeLoop::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                     BtMemoryInit reason) const noexcept {
    (void)owner;
    (void)BtNodeMemory<Memory>::Initialize(memory, reason);
}

uint8 BtRuntimeLoop::ClampedLoopCount(BehaviorTreeComponent& owner) const noexcept {
    const int32 count = numLoops_.GetValue(owner);
    if (count >= BtLoopMinCount && count <= BtLoopMaxCount) {
        return static_cast<uint8>(count);
    }

    // UE IntCastChecked<uint8>는 assert다. 값은 blackboard에서도 오므로 자른다(8.6절 7).
    const int32 clamped = count < BtLoopMinCount ? BtLoopMinCount : BtLoopMaxCount;
    Log::Warning(LogBehaviorTree,
                 "Behavior tree ({Asset}) decorator ({Node}) loop count {Count} is outside "
                 "{Min}-{Max}; using {Clamped}",
                 OwnerTemplate().AssetName(), NodeName(), count, BtLoopMinCount, BtLoopMaxCount,
                 clamped);
    return static_cast<uint8>(clamped);
}

void BtRuntimeLoop::OnNodeActivation(BtSearchData& search) const noexcept {
    const BtRuntimeComposite* parent = ParentNode();
    if (parent == nullptr) {
        return;
    }

    BehaviorTreeComponent& owner = search.Owner();
    Memory& memory = BtNodeMemory<Memory>::Get(search.NodeMemory(*this));
    const BtCompositeMemory& parentMemory = parent->CompositeMemory(search);
    // UE: 부모가 SimpleParallel이면 처음 들어올 때, 아니면 다른 가지에서 들어올 때 다시 센다.
    const bool specialParent = parent->UsesParallelTask();
    const bool entering = specialParent
                              ? parentMemory.currentChild == BtChildNotInitialized
                              : parentMemory.currentChild != static_cast<int16>(ChildIndex());
    const double now = BtDecoratorNow(owner);
    if (entering) {
        memory.remainingExecutions = ClampedLoopCount(owner);
        memory.timeStarted = now;
    }

    bool shouldLoop = false;
    if (infiniteLoop_) {
        // 무한 반복은 같은 탐색에서 한 번만 다시 고른다(UE).
        if (search.searchId != memory.searchId) {
            const float timeout = infiniteLoopTimeoutTime_.GetValue(owner);
            if (timeout < 0.0f || memory.timeStarted + timeout > now) {
                shouldLoop = true;
            }
        }

        memory.searchId = search.searchId;
    } else {
        if (memory.remainingExecutions > 0) {
            --memory.remainingExecutions;
        }

        shouldLoop = memory.remainingExecutions > 0;
    }

    if (shouldLoop) {
        parent->SetChildOverride(search, ChildIndex());
    }
}

Result<void> BtRuntimeLoop::StaticDescription(String& out) const noexcept {
    return AppendDecoratorDescription(*this, description_.View(), out);
}

Result<void> BtRuntimeLoop::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                  const uint8* memory, String& out) const noexcept {
    const Memory& loop = BtNodeMemory<Memory>::Get(memory);
    if (!infiniteLoop_) {
        return value_or_key::AppendFormatted(out, "loops remaining: {}",
                                             static_cast<int32>(loop.remainingExecutions));
    }

    const float timeout = infiniteLoopTimeoutTime_.GetValue(owner);
    if (!(timeout > 0.0f)) {
        return Result<void>::Success();
    }

    double remaining = timeout - (BtDecoratorNow(owner) - loop.timeStarted);
    if (remaining < 0.0) {
        remaining = 0.0;
    }

    auto prefixed = out.TryAppend("time remaining: ");
    if (!prefixed) {
        return prefixed;
    }

    return AppendSeconds(out, remaining);
}

BtDecoratorLoop::BtDecoratorLoop(Allocator& allocator) noexcept : BtDecorator(allocator) {
    (void)nodeName.TryAssign("Loop");
    numLoops.defaultValue = 3;
    infiniteLoopTimeoutTime.defaultValue = -1.0f;
    allowAbortNone_ = false;
    allowAbortLowerPriority_ = false;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorLoop::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    ValueOrBlackboardKeyInt loops = numLoops;
    ValueOrBlackboardKeyFloat timeout = infiniteLoopTimeoutTime;
    (void)loops.ResolveKey(context, "numLoops");
    (void)timeout.ResolveKey(context, "infiniteLoopTimeoutTime");
    String description(context.NodeAllocator());
    Result<void> described = Result<void>::Success();
    if (infiniteLoop) {
        if (timeout.key.IsNone() && timeout.defaultValue <= 0.0f) {
            described = description.TryAppend("infinite");
        } else {
            described = description.TryAppend("loop for ");
            if (described) {
                described = timeout.Describe(context, description);
            }

            if (described) {
                described = description.TryAppend(" seconds");
            }
        }
    } else {
        described = loops.Describe(context, description);
        if (described) {
            described = description.TryAppend(" loops");
        }
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeLoop>(loops, infiniteLoop, timeout, Move(description));
}

// --- BtRuntimeLoopUntil ---

BtRuntimeLoopUntil::BtRuntimeLoopUntil(const ValueOrBlackboardKeyEnum& requiredResult) noexcept
    : requiredResult_(requiredResult) {
    notifyDeactivation_ = true;
}

void BtRuntimeLoopUntil::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                          BtMemoryInit reason) const noexcept {
    (void)owner;
    (void)BtNodeMemory<Memory>::Initialize(memory, reason);
}

void BtRuntimeLoopUntil::OnNodeDeactivation(BtSearchData& search,
                                            BtNodeResult result) const noexcept {
    Memory& memory = BtNodeMemory<Memory>::Get(search.NodeMemory(*this));
    if (memory.searchId == search.searchId) {
        return;
    }

    memory.searchId = search.searchId;
    if (result == BtNodeResult::Aborted) {
        return;
    }

    const auto required = static_cast<BtNodeResult>(requiredResult_.GetValue(search.Owner()));
    const BtRuntimeComposite* parent = ParentNode();
    if (parent != nullptr && result != required) {
        parent->SetChildOverride(search, ChildIndex());
    }
}

BtDecoratorLoopUntil::BtDecoratorLoopUntil(Allocator& allocator) noexcept : BtDecorator(allocator) {
    // UE SetNodeName: 기본 결과 Succeeded의 이름이다.
    (void)nodeName.TryAssign("Loop Until Success");
    requiredResult.enumType = TypeIdOf<BtNodeResult>();
    requiredResult.defaultValue = static_cast<uint8>(BtNodeResult::Succeeded);
    allowAbortNone_ = false;
    allowAbortLowerPriority_ = false;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorLoopUntil::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    ValueOrBlackboardKeyEnum required = requiredResult;
    (void)required.ResolveKey(context, "requiredResult");
    const auto constant = static_cast<BtNodeResult>(required.defaultValue);
    if (required.key.IsNone() &&
        (constant == BtNodeResult::Aborted || constant == BtNodeResult::InProgress)) {
        // UE GetErrorMessage(편집기 오류).
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Tree}) decorator ({Node}) can't use '{Result}' as required "
                     "result; the branch never stops looping",
                     context.TreeName(), context.NodeName(),
                     constant == BtNodeResult::Aborted ? "Aborted" : "InProgress");
    }

    return context.MakeNode<BtRuntimeLoopUntil>(required);
}

// --- BtRuntimeTimeLimit ---

BtRuntimeTimeLimit::BtRuntimeTimeLimit(const ValueOrBlackboardKeyFloat& timeLimit,
                                       String description) noexcept
    : timeLimit_(timeLimit), description_(Move(description)) {
    notifyBecomeRelevant_ = true;
    notifyCeaseRelevant_ = true;
    notifyTick_ = true;
    tickIntervals_ = true;
}

void BtRuntimeTimeLimit::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                          BtMemoryInit reason) const noexcept {
    (void)owner;
    (void)BtNodeMemory<Memory>::Initialize(memory, reason);
}

void BtRuntimeTimeLimit::OnBecomeRelevant(BehaviorTreeComponent& owner,
                                          uint8* memory) const noexcept {
    SetNextTickTime(memory, timeLimit_.GetValue(owner));
}

void BtRuntimeTimeLimit::OnCeaseRelevant(BehaviorTreeComponent& owner,
                                         uint8* memory) const noexcept {
    (void)owner;
    BtNodeMemory<Memory>::Get(memory).elapsed = false;
}

bool BtRuntimeTimeLimit::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                    uint8* memory) const noexcept {
    (void)owner;
    return !BtNodeMemory<Memory>::Get(memory).elapsed;
}

void BtRuntimeTimeLimit::TickNode(BehaviorTreeComponent& owner, uint8* memory,
                                  float deltaSeconds) const noexcept {
    const float limit = timeLimit_.GetValue(owner);
    const float difference = deltaSeconds > limit ? deltaSeconds - limit : limit - deltaSeconds;
    if (deltaSeconds < limit && difference > BtKindaSmallNumber) {
        // UE ensureMsgf: tick 간격이 limit 전 Tick을 막아야 한다.
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) decorator ({Node}) ticked after {Delta} s, before its "
                   "time limit {Limit} s",
                   OwnerTemplate().AssetName(), NodeName(), deltaSeconds, limit);
    }

    BtNodeMemory<Memory>::Get(memory).elapsed = true;
    SetNextTickTime(memory, NumericLimits<float>::Max());
    owner.RequestBranchEvaluation(*this);
}

Result<void> BtRuntimeTimeLimit::StaticDescription(String& out) const noexcept {
    return AppendDecoratorDescription(*this, description_.View(), out);
}

Result<void> BtRuntimeTimeLimit::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                       const uint8* memory,
                                                       String& out) const noexcept {
    (void)owner;
    // 남은 시간은 tick 간격 special memory에 있다(읽기만 한다).
    float remaining = NextTickRemainingTime(const_cast<uint8*>(memory));
    if (remaining < 0.0f) {
        remaining = 0.0f;
    }

    auto prefixed = AppendDecoratorTexts(out, BtFailedResultName, " in ");
    if (!prefixed) {
        return prefixed;
    }

    auto seconds = AppendSeconds(out, remaining);
    if (!seconds) {
        return seconds;
    }

    return out.TryAppend("s");
}

BtDecoratorTimeLimit::BtDecoratorTimeLimit(Allocator& allocator) noexcept : BtDecorator(allocator) {
    (void)nodeName.TryAssign("TimeLimit");
    timeLimit.defaultValue = 5.0f;
    flowAbortMode = BtFlowAbortMode::Self;
    allowAbortLowerPriority_ = false;
    allowAbortNone_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorTimeLimit::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    ValueOrBlackboardKeyFloat limit = timeLimit;
    (void)limit.ResolveKey(context, "timeLimit");
    String description(context.NodeAllocator());
    auto described = AppendDecoratorTexts(description, BtFailedResultName, " after ");
    if (described) {
        described = limit.Describe(context, description);
    }

    if (described) {
        described = description.TryAppend(" s");
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeTimeLimit>(limit, Move(description));
}

} // namespace rocks
