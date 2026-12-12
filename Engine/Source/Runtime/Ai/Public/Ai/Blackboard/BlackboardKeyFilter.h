#pragma once

#include <Ai/Blackboard/BlackboardKeyType.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Base/Guid.h>
#include <Core/Result.h>

namespace rocks {

class TypeRegistry;

// key 선택자가 받는 key 종류 하나다(UE FBlackboardKeySelector::AllowedTypes의 key 종류 객체 —
// Docs/Design/AiRuntime 2.7절). baseClass는 Object·Class, enumType은 Enum에만 쓴다.
//
// 사용 예:
//   BlackboardKeyFilter actors{BlackboardKeyKind::Object, TypeIdOf<Actor>(), {}};
//   if (actors.Allows(*layout.KeyType(key), types)) { ... }
struct ROCKS_AI_API BlackboardKeyFilter {
    BlackboardKeyKind kind = BlackboardKeyKind::Bool;
    // 0이면 Object(제한 없음)다.
    Guid baseClass;
    Guid enumType;
    // Struct key의 struct 형식이다(2.11.1절).
    Guid structType;

    // key 종류가 이 filter에 맞는지다(UE IsAllowedByFilter): 종류가 같고, Object·Class는 key의
    // baseClass가 filter의 baseClass와 같거나 그 파생, Enum은 enumType이 같고, Struct는 struct
    // 형식이 같다(파생은 받지 않는다 — UE). 파생 판단이 실패(없는 타입 등)하면 거짓이다.
    bool Allows(const BlackboardKeyType& keyType, TypeRegistry& types) const noexcept;
};

} // namespace rocks
