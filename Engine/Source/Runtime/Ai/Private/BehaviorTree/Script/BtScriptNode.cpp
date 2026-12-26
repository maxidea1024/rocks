#include "../../AiLog.h"
#include "BtScriptOwner.h"

#include <Ai/AiTypes.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Script/BtScriptNode.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiController.h>
#include <World/Actor.h>
#include <World/World.h>

// 스크립트 노드 공통 기반의 본문이다(Docs/Design/AiRuntime 14.3절·14.9절).
namespace rocks {

namespace {

// 노드가 쓰는 blackboard로 function(BlackboardComponent&)을 부른다. 떨어졌거나 blackboard가 없으면
// 거짓이다.
template <class Function>
bool WithScriptBlackboard(const BtScriptCallState& call, Function&& function) noexcept {
    bool found = false;
    static_cast<void>(WithBtScriptOwner<BtRuntimeNode>(
        call, [&](BehaviorTreeComponent& component, const BtRuntimeNode&) noexcept {
            auto done = component.WithBlackboard(
                [&](BlackboardComponent& blackboard) noexcept { function(blackboard); });
            found = done.IsOk();
        }));
    return found;
}

// 쓰기 하나를 한다. blackboard가 없으면 NotReady다.
template <class Function>
Result<void> WriteScriptBlackboard(const BtScriptCallState& call, Function&& write) noexcept {
    Result<void> written = Result<void>::Success();
    const bool found = WithScriptBlackboard(
        call, [&](BlackboardComponent& blackboard) noexcept { written = write(blackboard); });
    return found ? Move(written) : Result<void>::Failure(ErrorCode::NotReady);
}

} // namespace

BtScriptNode::BtScriptNode(Allocator& allocator) noexcept {
    static_cast<void>(allocator);
}

WeakObjectRef<Actor> BtScriptNode::OwnerActor() const noexcept {
    return WeakObjectRef<Actor>(call_.ownerActor);
}

WeakObjectRef<AiController> BtScriptNode::OwnerController() const noexcept {
    return WeakObjectRef<AiController>(call_.ownerController);
}

WeakObjectRef<BehaviorTreeComponent> BtScriptNode::OwnerComponent() const noexcept {
    return WeakObjectRef<BehaviorTreeComponent>(call_.component);
}

WeakObjectRef<BlackboardComponent> BtScriptNode::OwnerBlackboard() const noexcept {
    ObjectHandle blackboard;
    static_cast<void>(WithBtScriptOwner<BtRuntimeNode>(
        call_, [&](BehaviorTreeComponent& component, const BtRuntimeNode&) noexcept {
            blackboard = component.Blackboard();
        }));
    return WeakObjectRef<BlackboardComponent>(blackboard);
}

// --- blackboard 값 ---

WeakObjectRef<Object>
BtScriptNode::BlackboardValueAsObject(const BlackboardScriptKey& key) const noexcept {
    WeakObjectRef<Object> value;
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsObject(key.keyName.View());
    }));
    return value;
}

WeakObjectRef<Actor>
BtScriptNode::BlackboardValueAsActor(const BlackboardScriptKey& key) const noexcept {
    WeakObjectRef<Actor> value;
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsActor(key.keyName.View());
    }));
    return value;
}

ClassRef<Actor>
BtScriptNode::BlackboardValueAsClass(const BlackboardScriptKey& key) const noexcept {
    ClassRef<Actor> value;
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsClass(key.keyName.View());
    }));
    return value;
}

uint8 BtScriptNode::BlackboardValueAsEnum(const BlackboardScriptKey& key) const noexcept {
    uint8 value = 0;
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsEnum(key.keyName.View());
    }));
    return value;
}

int32 BtScriptNode::BlackboardValueAsInt(const BlackboardScriptKey& key) const noexcept {
    int32 value = 0;
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsInt(key.keyName.View());
    }));
    return value;
}

float BtScriptNode::BlackboardValueAsFloat(const BlackboardScriptKey& key) const noexcept {
    float value = 0.0f;
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsFloat(key.keyName.View());
    }));
    return value;
}

bool BtScriptNode::BlackboardValueAsBool(const BlackboardScriptKey& key) const noexcept {
    bool value = false;
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsBool(key.keyName.View());
    }));
    return value;
}

Vec3d BtScriptNode::BlackboardValueAsVector(const BlackboardScriptKey& key) const noexcept {
    Vec3d value = AiInvalidLocation;
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsVector(key.keyName.View());
    }));
    return value;
}

Rotator<double>
BtScriptNode::BlackboardValueAsRotator(const BlackboardScriptKey& key) const noexcept {
    Rotator<double> value = AiInvalidRotation;
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsRotator(key.keyName.View());
    }));
    return value;
}

Result<String>
BtScriptNode::BlackboardValueAsString(const BlackboardScriptKey& key) const noexcept {
    Result<String> value = Result<String>::Success(String(key.keyName.GetAllocator()));
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsString(key.keyName.View());
    }));
    return value;
}

Result<String> BtScriptNode::BlackboardValueAsName(const BlackboardScriptKey& key) const noexcept {
    Result<String> value = Result<String>::Success(String(key.keyName.GetAllocator()));
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        value = blackboard.ScriptValueAsName(key.keyName.View());
    }));
    return value;
}

void BtScriptNode::SetBlackboardValueAsObject(const BlackboardScriptKey& key,
                                              WeakObjectRef<Object> value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsObject(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::SetBlackboardValueAsClass(const BlackboardScriptKey& key,
                                             ClassRef<Actor> value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsClass(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::SetBlackboardValueAsEnum(const BlackboardScriptKey& key, uint8 value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsEnum(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::SetBlackboardValueAsInt(const BlackboardScriptKey& key, int32 value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsInt(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::SetBlackboardValueAsFloat(const BlackboardScriptKey& key, float value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsFloat(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::SetBlackboardValueAsBool(const BlackboardScriptKey& key, bool value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsBool(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::SetBlackboardValueAsVector(const BlackboardScriptKey& key,
                                              Vec3d value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsVector(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::SetBlackboardValueAsRotator(const BlackboardScriptKey& key,
                                               Rotator<double> value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsRotator(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::SetBlackboardValueAsString(const BlackboardScriptKey& key,
                                              StringView value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsString(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::SetBlackboardValueAsName(const BlackboardScriptKey& key,
                                            StringView value) noexcept {
    const Result<void> written =
        WriteScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
            return blackboard.ScriptSetValueAsName(key.keyName.View(), value);
        });
    if (!written) {
        WarnBlackboardWrite(key, written.Error());
    }
}

void BtScriptNode::ClearBlackboardValue(const BlackboardScriptKey& key) noexcept {
    static_cast<void>(WithScriptBlackboard(call_, [&](BlackboardComponent& blackboard) noexcept {
        blackboard.ScriptClearValue(key.keyName.View());
    }));
}

void BtScriptNode::WarnBlackboardWrite(const BlackboardScriptKey& key, ErrorCode error) noexcept {
    if ((call_.warned & BtScriptCallState::WarnedBlackboardWrite) != 0) {
        return;
    }

    call_.warned |= BtScriptCallState::WarnedBlackboardWrite;
    Log::Warning(LogBehaviorTree,
                 "Behavior tree script node {Node} could not set blackboard key {Key} ({Error})",
                 BtScriptNodeName(call_), key.keyName.View(), ErrorCodeName(error));
}

} // namespace rocks
