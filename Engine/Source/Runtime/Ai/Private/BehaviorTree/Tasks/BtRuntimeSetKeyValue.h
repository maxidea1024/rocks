#pragma once

#include "../../AiLog.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyClass.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyEnum.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyInt.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyName.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyObject.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyRotator.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyString.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyStruct.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyVector.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>

namespace rocks {

// key 하나에 value를 쓴다(UE FBlackboard::SetBlackboardKeyValue의 종류별 SetValue). 값이 다른
// key에서 오면 지금 blackboard 값을 읽어 쓴다.
inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyBool& value) noexcept {
    return blackboard.SetValueAsBool(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyInt& value) noexcept {
    return blackboard.SetValueAsInt(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyFloat& value) noexcept {
    return blackboard.SetValueAsFloat(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyEnum& value) noexcept {
    return blackboard.SetValueAsEnum(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyName& value) noexcept {
    return blackboard.SetValueAsName(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyString& value) noexcept {
    return blackboard.SetValueAsString(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyVector& value) noexcept {
    return blackboard.SetValueAsVector(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyRotator& value) noexcept {
    return blackboard.SetValueAsRotator(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyObject& value) noexcept {
    return blackboard.SetValueAsObject(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyClass& value) noexcept {
    return blackboard.SetValueAsClass(key, value.GetValue(&blackboard));
}

inline Result<void> BtWriteKeyValue(BlackboardComponent& blackboard, BlackboardKey key,
                                    const ValueOrBlackboardKeyStruct& value) noexcept {
    const void* source = value.GetValue(&blackboard);
    if (source == nullptr) {
        // 기본값 struct가 비었고 값 key도 없다(UE는 빈 FInstancedStruct를 쓴다 — 8.6절).
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return blackboard.SetValueAsStruct(key, value.StructType(), source);
}

// BtTaskSetKeyValue* 실행 노드다(UE UBTTask_SetKeyValue* — Docs/Design/AiRuntime 8.5절).
// ValueOrKey는 ValueOrBlackboardKey* 형식 하나다. key가 없으면 Failed, 값 key가 쓸 key와 같으면
// 쓰지 않고 Succeeded, 쓰기 실패는 Warning 로그 뒤 Failed다(AID6).
template <class ValueOrKey>
class BtRuntimeSetKeyValue final : public BtRuntimeTask {
public:
    BtRuntimeSetKeyValue(BlackboardKey key, ValueOrKey&& value, String description) noexcept
        : key_(key), value_(Move(value)), description_(Move(description)) {
    }

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override {
        (void)memory;
        if (key_ == InvalidBlackboardKey) {
            return BtNodeResult::Failed;
        }

        if (value_.keyId == key_) {
            // UE: 같은 key면 쓸 것이 없다.
            return BtNodeResult::Succeeded;
        }

        Result<void> written = Result<void>::Failure(ErrorCode::NotFound);
        (void)owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
            written = BtWriteKeyValue(blackboard, key_, value_);
        });
        if (!written) {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Asset}) task ({Node}) could not set blackboard key "
                         "({Key}): {Error}",
                         OwnerTemplate().AssetName(), NodeName(), key_,
                         ErrorCodeName(written.Error()));
            return BtNodeResult::Failed;
        }

        return BtNodeResult::Succeeded;
    }

    Result<void> StaticDescription(String& out) const noexcept override {
        return out.TryAppend(description_.View());
    }

private:
    BlackboardKey key_;
    ValueOrKey value_;
    String description_;
};

} // namespace rocks
