#pragma once

#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
#include <Object/InstancedStruct.h>

namespace rocks {

class BehaviorTreeComponent;
class BlackboardComponent;
class BtBuildContext;

// 노드 속성 하나를 struct 상수 또는 blackboard key로 받는 값이다(UE FValueOrBBKey_Struct —
// Docs/Design/ AiRuntime 8.2절). key가 None이면 struct 상수다. 실행 노드는 만들 때 사본을
// ResolveKey로 풀어 가진다(AID37).
//
// 사용 예(에셋 노드 속성과 실행 노드):
//   ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyStruct point; //
//   point.defaultValue.Emplace<PatrolPoint>(...) const auto* point = static_cast<const
//   PatrolPoint*>(point_.GetValue(owner));
//
// 스레드: 노드를 가진 쪽 스레드 전용이다.
ROCKS_STRUCT()
struct ROCKS_AI_API ValueOrBlackboardKeyStruct {
    ROCKS_GENERATED_BODY()

    // other를 복사한다(key 번호 포함). 상수 struct는 allocator로 깊은 복사한다. 오류: 할당
    // 실패·복사할 수 없는 struct(그러면 이것은 그대로다).
    Result<void> TryCopyFrom(const ValueOrBlackboardKeyStruct& other,
                             Allocator& allocator) noexcept;

    // key 번호를 트리 blackboard 사본(context.Blackboard())으로 푼다(AID37). key가 None이면 할 일이
    // 없다(참). 트리에 blackboard가 없거나, key가 없거나, key 종류가 맞지 않으면 Warning 로그 뒤
    // 상수를 쓴다(거짓). property는 로그에 쓰는 속성 이름이다.
    bool ResolveKey(const BtBuildContext& context, StringView property) noexcept;

    // 값을 읽는다(UE GetValue). key 번호가 있고 그 key가 같은 struct 형식이면 key 값, 아니면
    // 상수다(상수가 비면 null). 형식은 StructType()이다.
    const void* GetValue(const BlackboardComponent* blackboard) const noexcept;

    // owner의 blackboard를 빌려 읽는다(blackboard가 없으면 상수).
    const void* GetValue(const BehaviorTreeComponent& owner) const noexcept;

    // 상수 struct 형식이다(비면 0).
    TypeId StructType() const noexcept {
        return defaultValue.IsEmpty() ? TypeId{} : defaultValue.Type().Id();
    }

    // 설명을 out 끝에 붙인다(UE ToString — key가 있으면 `Key: {이름}`, 아니면 상수 글자).
    // 오류: 할당 실패.
    Result<void> Describe(const BtBuildContext& context, String& out) const noexcept;

    // blackboard key 이름이다(None이면 상수 — UE Key).
    ROCKS_PROPERTY(Edit, Category = "Value") Name key;

    // 상수 값이다(UE DefaultValue).
    ROCKS_PROPERTY(Edit, Category = "Value") InstancedStruct<> defaultValue;

    // 푼 key 번호다(실행 값 — 무효면 상수).
    ROCKS_NATIVE() BlackboardKey keyId = InvalidBlackboardKey;
};

} // namespace rocks
