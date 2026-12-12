#pragma once

#include <Ai/Blackboard/BlackboardEntry.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// blackboard 에셋이다(UE UBlackboardData — Docs/Design/AiRuntime 2.3절). 부모 사슬 key가 먼저
// 번호를 받는다. 실행기는 이 객체를 쥐지 않고 BuildBlackboardLayout이 만든 사본을 쓴다(AID2).
//
// 사용 예(코드로 만들기):
//   auto made = registry.NewObject<BlackboardData>(access, TypeIdOf<BlackboardData>());
//   // 쓰기 Borrow 안에서 keys에 BlackboardEntry를 넣고 UpdateSelfKey(selfName)를 부른다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_AI_API BlackboardData final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    // 자기 Actor key 이름이다(UE FBlackboard::KeySelf). AiController가 Pawn을 넣는다(AI2).
    static constexpr StringView SelfKeyName = "SelfActor";

    explicit BlackboardData(Allocator& allocator) noexcept : keys(allocator) {
    }

    // SelfActor key를 맞춘다(UE UpdatePersistentKey<UBlackboardKeyType_Object>(KeySelf) — AID11):
    // 부모가 없고 selfKey 항목이 없으면 baseClass = Actor인 Object key를 끝에 더하고, 부모가
    // 있고 자기 항목에 있으면 뺀다(부모 사슬이 가진다). selfKey는 엔진 이름 pool에 넣은
    // SelfKeyName이다. 쓰기 Borrow 안에서 부른다. 오류: None selfKey InvalidArgument, 할당 실패.
    Result<void> UpdateSelfKey(Name selfKey) noexcept;

    // 부모 blackboard다(null이면 뿌리).
    ROCKS_PROPERTY(Edit, Category = "Parent") ObjectRef<BlackboardData> parent;
    // 이 에셋의 key다(부모 사슬과 이름이 겹치면 무효 — 사본 만들기가 거부한다).
    ROCKS_PROPERTY(Edit, Category = "Blackboard", ElementTitle = "entryName")
    Array<BlackboardEntry> keys;
};

} // namespace rocks
