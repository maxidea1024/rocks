#pragma once

#include <Ai/BehaviorTree/Script/BtScriptCallState.h>
#include <Ai/Blackboard/BlackboardScriptKey.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class Actor;
class AiController;
class BehaviorTreeComponent;
class BlackboardComponent;

// Sparks로 만드는 behavior tree 노드의 공통 기반이다(Docs/Design/AiRuntime 14.3절). 직접 파생하지
// 않고 BtScriptTask·BtScriptDecorator·BtScriptService에서 파생한다. 객체는 실행 노드가 BT
// instance마다 World에 만들고 파괴한다(AID82). 저장·복제하지 않는다.
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, Abstract)
class ROCKS_AI_API BtScriptNode : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit BtScriptNode(Allocator& allocator) noexcept;

    // --- 스크립트가 부르는 함수 ---

    // component 주인 Actor와, 그것이 AiController면 그것이다(UE ActorOwner·AIOwner — AID94). 노드가
    // 떨어졌으면(만들기 전·파괴 뒤) 비었다.
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<Actor> OwnerActor() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<AiController> OwnerController() const noexcept;

    // component와 그 blackboard다(UE GetOwnerComponent·GetOwnersBlackboard). 떨어졌거나
    // blackboard가 없으면 비었다.
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<BehaviorTreeComponent> OwnerComponent() const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<BlackboardComponent> OwnerBlackboard() const noexcept;

    // --- blackboard 값(UE BTFunctionLibrary — 14.9절 AI7c3) ---
    //
    // 읽기: key·blackboard가 없거나 종류가 다르면 그 종류의 무효 값이다(BlackboardComponent 읽기와
    // 같다. Actor·Class는 Actor가 아니면 비었다).
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<Object> BlackboardValueAsObject(const BlackboardScriptKey& key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<Actor> BlackboardValueAsActor(const BlackboardScriptKey& key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    ClassRef<Actor> BlackboardValueAsClass(const BlackboardScriptKey& key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    uint8 BlackboardValueAsEnum(const BlackboardScriptKey& key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    int32 BlackboardValueAsInt(const BlackboardScriptKey& key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    float BlackboardValueAsFloat(const BlackboardScriptKey& key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool BlackboardValueAsBool(const BlackboardScriptKey& key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Vec3d BlackboardValueAsVector(const BlackboardScriptKey& key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Rotator<double> BlackboardValueAsRotator(const BlackboardScriptKey& key) const noexcept;
    // 값의 사본이다. Name은 글자로 준다(None은 빈 문자열). 오류: 할당 실패.
    ROCKS_FUNCTION(ScriptCallable)
    Result<String> BlackboardValueAsString(const BlackboardScriptKey& key) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Result<String> BlackboardValueAsName(const BlackboardScriptKey& key) const noexcept;

    // 쓰기: 실패하면 객체마다 한 번 Warning이다(tick마다 부를 수 있다). Name의 빈 문자열은
    // None이다.
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsObject(const BlackboardScriptKey& key,
                                    WeakObjectRef<Object> value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsClass(const BlackboardScriptKey& key, ClassRef<Actor> value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsEnum(const BlackboardScriptKey& key, uint8 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsInt(const BlackboardScriptKey& key, int32 value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsFloat(const BlackboardScriptKey& key, float value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsBool(const BlackboardScriptKey& key, bool value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsVector(const BlackboardScriptKey& key, Vec3d value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsRotator(const BlackboardScriptKey& key,
                                     Rotator<double> value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsString(const BlackboardScriptKey& key, StringView value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SetBlackboardValueAsName(const BlackboardScriptKey& key, StringView value) noexcept;
    // 값을 비운다. key가 없으면 할 일이 없다.
    ROCKS_FUNCTION(ScriptCallable)
    void ClearBlackboardValue(const BlackboardScriptKey& key) noexcept;

    // --- 실행 노드(C++) ---

    // 호출 상태다(실행 노드가 채우고 읽는다 — AID93).
    BtScriptCallState& CallState() noexcept {
        return call_;
    }

    const BtScriptCallState& CallState() const noexcept {
        return call_;
    }

private:
    void WarnBlackboardWrite(const BlackboardScriptKey& key, ErrorCode error) noexcept;

    ROCKS_NATIVE() BtScriptCallState call_;
};

} // namespace rocks
