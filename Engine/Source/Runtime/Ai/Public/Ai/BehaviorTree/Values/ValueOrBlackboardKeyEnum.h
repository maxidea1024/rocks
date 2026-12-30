#pragma once

#include <Ai/Blackboard/BlackboardTypes.h>
#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>

namespace rocks {

class BehaviorTreeComponent;
class BlackboardComponent;
class BtBuildContext;

// 노드 속성 하나를 enum 상수 또는 blackboard key로 받는 값이다(UE FValueOrBBKey_Enum — Docs/Design/
// AiRuntime 8.2절). key가 None이면 enum 상수다. 실행 노드는 만들 때 사본을 ResolveKey로 풀어
// 가진다(AID37).
//
// 사용 예(에셋 노드 속성과 실행 노드):
//   ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyEnum result; // enumType =
//   TypeIdOf<BtNodeResult>() const auto value = static_cast<BtNodeResult>(result_.GetValue(owner));
//
// 스레드: 노드를 가진 쪽 스레드 전용이다.
ROCKS_STRUCT()
struct ROCKS_AI_API ValueOrBlackboardKeyEnum {
    ROCKS_GENERATED_BODY()

    // other를 복사한다(key 번호 포함). 실패하지 않는다(다른 값 또는 key와 같은 꼴).
    Result<void> TryCopyFrom(const ValueOrBlackboardKeyEnum& other) noexcept {
        *this = other;
        return Result<void>::Success();
    }

    // key 번호를 트리 blackboard 사본(context.Blackboard())으로 푼다(AID37). key가 None이면 할 일이
    // 없다(참). 트리에 blackboard가 없거나, key가 없거나, key 종류가 맞지 않으면 Warning 로그 뒤
    // 상수를 쓴다(거짓). property는 로그에 쓰는 속성 이름이다.
    bool ResolveKey(const BtBuildContext& context, StringView property) noexcept;

    // 값을 읽는다(UE GetValue). key 번호가 있고 그 key 종류가 맞으면 key 값, 아니면 상수다.
    uint8 GetValue(const BlackboardComponent* blackboard) const noexcept;

    // owner의 blackboard를 빌려 읽는다(blackboard가 없으면 상수).
    uint8 GetValue(const BehaviorTreeComponent& owner) const noexcept;

    // 설명을 out 끝에 붙인다(UE ToString — key가 있으면 `Key: {이름}`, 아니면 상수 글자).
    // 오류: 할당 실패.
    Result<void> Describe(const BtBuildContext& context, String& out) const noexcept;

    // blackboard key 이름이다(None이면 상수 — UE Key).
    ROCKS_PROPERTY(Edit, Category = "Value") Name key;

    // 값 enum 형식이다(UE EnumType — key enumType과 같아야 한다).
    ROCKS_PROPERTY(Edit, Category = "Value") Guid enumType;

    // 상수 값이다(UE DefaultValue).
    ROCKS_PROPERTY(Edit, Category = "Value") uint8 defaultValue = 0;

    // 푼 key 번호다(실행 값 — 무효면 상수).
    ROCKS_NATIVE() BlackboardKey keyId = InvalidBlackboardKey;
};

} // namespace rocks
