#include "WorldConditionStateMemory.h"
#include "WorldConditionsLog.h"

#include <Core/Move.h>
#include <WorldConditions/WorldConditionContext.h>
#include <WorldConditions/WorldConditionLimits.h>
#include <WorldConditions/WorldConditionState.h>

// 조건 식의 활성화와 평가다(UE FWorldConditionContext — Docs/Design/SmartObject 2.5절).
namespace rocks {

namespace {

// 접기 칸 하나를 바깥 칸과 묶는 방법이다(UE EWorldConditionOperator — Copy는 새 괄호의 첫 값).
enum class FoldOperator : uint8 {
    Copy,
    And,
    Or
};

// 괄호 깊이마다 답과 연산을 하나씩 두고 접는다. 조건의 답은 그 깊이보다 한 칸 안쪽에 놓는다.
class ConditionFold {
public:
    // conditionOperator는 이 조건 앞의 연산이다. value가 이 조건의 답, nextDepth가 다음 조건의
    // 깊이다.
    void Add(FoldOperator conditionOperator, bool value, uint8 nextDepth) noexcept {
        operators_[depth_] = conditionOperator;
        uint8 at = static_cast<uint8>((nextDepth > depth_ ? nextDepth : depth_) + 1);
        values_[at] = value;
        while (at > nextDepth) {
            --at;
            values_[at] = Merge(operators_[at], values_[at], values_[at + 1]);
            operators_[at] = FoldOperator::Copy;
        }

        depth_ = nextDepth;
    }

    bool Answer() const noexcept {
        return values_[0];
    }

private:
    static constexpr usize SlotCount = usize{WorldConditionMaxDepth} + 2;

    static bool Merge(FoldOperator fold, bool left, bool right) noexcept {
        switch (fold) {
        case FoldOperator::Copy:
            return right;
        case FoldOperator::And:
            return left && right;
        case FoldOperator::Or:
            return left || right;
        }

        return false;
    }

    bool values_[SlotCount]{};
    FoldOperator operators_[SlotCount]{};
    uint8 depth_ = 0;
};

} // namespace

// 조건의 콜백을 부르는 동안이다. 문맥이 지금의 조건을 알게 하고, 나갈 때 앞 값으로 되돌린다: 바깥
// 조건의 콜백이 같은 문맥으로 다른 상태를 부를 수 있다. memory는 이 객체보다 오래 산다.
class WorldConditionState::CallScope {
public:
    CallScope(WorldConditionContext& context,
              const SharedPtr<WorldConditionStateMemory>& memory) noexcept
        : context_(context), memory_(*memory), outer_(context.calling_),
          outerIndex_(context.callingIndex_) {
        memory_.calling = true;
        context_.calling_ = &memory;
    }

    CallScope(const CallScope&) = delete;
    CallScope& operator=(const CallScope&) = delete;

    ~CallScope() noexcept {
        context_.calling_ = outer_;
        context_.callingIndex_ = outerIndex_;
        memory_.calling = false;
    }

    // 이제 조건 index를 부른다.
    void SetCondition(usize index) noexcept {
        context_.callingIndex_ = static_cast<uint8>(index);
    }

private:
    WorldConditionContext& context_;
    WorldConditionStateMemory& memory_;
    const SharedPtr<WorldConditionStateMemory>* outer_;
    uint8 outerIndex_;
};

WorldConditionState::WorldConditionState(Allocator& allocator) noexcept : allocator_(&allocator) {
}

WorldConditionState::WorldConditionState(WorldConditionState&& other) noexcept
    : allocator_(other.allocator_), query_(Move(other.query_)), memory_(Move(other.memory_)),
      emptyActive_(other.emptyActive_) {
    other.emptyActive_ = false;
}

WorldConditionState& WorldConditionState::operator=(WorldConditionState&& other) noexcept {
    if (this != &other) {
        Release();
        allocator_ = other.allocator_;
        query_ = Move(other.query_);
        memory_ = Move(other.memory_);
        emptyActive_ = other.emptyActive_;
        other.emptyActive_ = false;
    }

    return *this;
}

WorldConditionState::~WorldConditionState() noexcept {
    Release();
}

void WorldConditionState::Release() noexcept {
    // 빈 식은 비활성화할 조건이 없으므로 알리지 않는다.
    if (memory_.Get() == nullptr) {
        return;
    }

    if (memory_->active) {
        Log::Error(
            LogWorldConditions,
            "Condition state was destroyed while active; its conditions were not deactivated");
    }

    memory_->released = true;
}

bool WorldConditionState::IsActive() const noexcept {
    return memory_.Get() != nullptr ? memory_->active : emptyActive_;
}

bool WorldConditionState::RefuseReentry(const char* operation) const noexcept {
    if (memory_.Get() == nullptr || !memory_->calling) {
        return false;
    }

    Log::Error(LogWorldConditions, "{Operation} was called from a condition of the same state",
               operation);
    return true;
}

bool WorldConditionState::RefuseLayout(const WorldConditionContext& context,
                                       const char* operation) const noexcept {
    if (&context.Layout() == &query_->Layout()) {
        return false;
    }

    Log::Error(LogWorldConditions,
               "{Operation} was called with a context made for another schema layout", operation);
    return true;
}

Result<void>
WorldConditionState::Initialize(SharedPtr<const WorldConditionTemplate> query) noexcept {
    if (RefuseReentry("Initialize")) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (IsActive()) {
        Log::Error(LogWorldConditions, "Condition state can't be initialized while it is active");
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (query.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SharedPtr<WorldConditionStateMemory> memory;
    if (!query->IsEmpty()) {
        auto made = WorldConditionStateMemory::Make(query, *allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        memory = Move(made.Value());
    }

    query_ = Move(query);
    memory_ = Move(memory);
    return Result<void>::Success();
}

bool WorldConditionState::Activate(WorldConditionContext& context) noexcept {
    if (query_.Get() == nullptr) {
        Log::Error(LogWorldConditions, "Condition state can't be activated before Initialize");
        return false;
    }

    if (memory_.Get() == nullptr) {
        emptyActive_ = true;
        return true;
    }

    if (RefuseReentry("Activate") || RefuseLayout(context, "Activate")) {
        return false;
    }

    if (memory_->active) {
        return true;
    }

    // 콜백이 이 객체를 없애도 memory와 template은 부르는 동안 산다.
    const SharedPtr<WorldConditionStateMemory> memory = memory_;
    const auto conditions = memory->Query().Items();
    memory->ClearCache();
    CallScope scope(context, memory);
    usize activated = 0;
    bool succeeded = true;
    while (succeeded && activated < conditions.Size()) {
        scope.SetCondition(activated);
        succeeded = conditions[activated].condition->Activate(context, memory->StateOf(activated));
        if (succeeded) {
            ++activated;
            // 콜백이 이 상태를 없앴으면 나중에 비활성화할 사람이 없다.
            succeeded = !memory->released;
        }
    }

    if (!succeeded) {
        while (activated-- > 0) {
            scope.SetCondition(activated);
            conditions[activated].condition->Deactivate(context, memory->StateOf(activated));
        }
    }

    memory->active = succeeded;
    return succeeded;
}

bool WorldConditionState::IsTrue(WorldConditionContext& context) noexcept {
    if (query_.Get() == nullptr) {
        Log::Error(LogWorldConditions, "Condition state can't be evaluated before Initialize");
        return false;
    }

    if (memory_.Get() == nullptr) {
        return true;
    }

    if (RefuseReentry("IsTrue") || RefuseLayout(context, "IsTrue")) {
        return false;
    }

    if (!memory_->active) {
        Log::Error(LogWorldConditions, "Conditions can't be evaluated before they are activated");
        return false;
    }

    if (memory_->cachedResult.HasValue()) {
        return memory_->cachedResult.Value();
    }

    const SharedPtr<WorldConditionStateMemory> memory = memory_;
    const auto conditions = memory->Query().Items();
    const uint32 generation = memory->generation;
    bool cacheable = true;
    ConditionFold fold;
    CallScope scope(context, memory);
    for (usize index = 0; index < conditions.Size(); ++index) {
        const WorldConditionTemplate::Item& condition = conditions[index];
        WorldConditionStateMemory::Item& item = memory->items[index];
        bool value = false;
        if (item.cached.HasValue()) {
            value = item.cached.Value();
        } else {
            const uint32 itemGeneration = item.generation;
            scope.SetCondition(index);
            const WorldConditionResult result =
                condition.condition->Evaluate(context, memory->StateOf(index));
            value = result.value != condition.invert;
            cacheable = cacheable && result.canBeCached;
            // 평가하는 동안 무효화된 답은 이미 옛 답일 수 있다.
            if (result.canBeCached && item.generation == itemGeneration) {
                item.cached = value;
            }
        }

        const FoldOperator foldOperator =
            index == 0
                ? FoldOperator::Copy
                : (condition.conditionOperator == WorldConditionOperator::And ? FoldOperator::And
                                                                              : FoldOperator::Or);
        fold.Add(foldOperator, value, condition.nextDepth);
    }

    if (cacheable && memory->generation == generation) {
        memory->cachedResult = fold.Answer();
    }

    return fold.Answer();
}

void WorldConditionState::Deactivate(WorldConditionContext& context) noexcept {
    emptyActive_ = false;
    if (RefuseReentry("Deactivate") || !IsActive() || RefuseLayout(context, "Deactivate")) {
        return;
    }

    const SharedPtr<WorldConditionStateMemory> memory = memory_;
    const auto conditions = memory->Query().Items();
    // 먼저 내린다: 콜백이 이 상태를 없애도 남은 조건까지 여기서 비활성화한다.
    memory->active = false;
    CallScope scope(context, memory);
    for (usize index = conditions.Size(); index-- > 0;) {
        scope.SetCondition(index);
        conditions[index].condition->Deactivate(context, memory->StateOf(index));
    }

    memory->ClearCache();
}

} // namespace rocks
