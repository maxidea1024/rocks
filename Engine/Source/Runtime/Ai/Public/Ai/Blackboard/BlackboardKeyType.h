#pragma once

#include <Ai/Blackboard/BlackboardTypes.h>
#include <Base/Guid.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Meta/TypeSchema.h>
#include <Object/InstancedStruct.h>

namespace rocks {

// blackboard key 하나의 값 종류와 설정이다(UE UBlackboardKeyType_* 객체의 설정 필드 —
// Docs/Design/AiRuntime 2.2절, AID3). kind에 맞는 필드만 쓴다. 기본값은 UE와 같다.
//
// 사용 예:
//   BlackboardKeyType target(allocator);
//   target.kind = BlackboardKeyKind::Object;
//   target.baseClass = TypeIdOf<Actor>();
//
//   BlackboardKeyType point(allocator);
//   point.kind = BlackboardKeyKind::Struct;
//   (void)point.structDefault.Emplace<PatrolPoint>(types, allocator);
ROCKS_STRUCT()
struct ROCKS_AI_API BlackboardKeyType {
    ROCKS_GENERATED_BODY()

    explicit BlackboardKeyType(Allocator& allocator) noexcept : stringDefault(allocator) {
    }

    // other를 복사한다(structDefault는 이 값의 allocator로 깊은 복사). 실패(OutOfMemory·복사할 수
    // 없는 struct Unsupported)면 이것은 그대로다.
    Result<void> TryCopyFrom(const BlackboardKeyType& other) noexcept;

    // Struct key의 struct 형식이다(structDefault가 비었거나 다른 종류면 0 — 2.11.1절).
    TypeId StructType() const noexcept {
        return kind == BlackboardKeyKind::Struct && !structDefault.IsEmpty()
                   ? structDefault.Type().Id()
                   : TypeId{};
    }

    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeyKind kind = BlackboardKeyKind::Bool;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") bool boolDefault = false;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") int32 intDefault = 0;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") float floatDefault = 0.0f;
    // Enum key의 enum TypeId다(0이면 없음 — 설명이 UNKNOWN!).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") Guid enumType;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") uint8 enumDefault = 0;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") Name nameDefault;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") String stringDefault;
    // Vector·Rotator key: 거짓이면 기본값이 무효 값이다(UE bUseDefaultValue).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") bool useDefaultValue = false;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") Vec3d vectorDefault;
    ROCKS_PROPERTY(Edit, Category = "Blackboard") Rotator<double> rotatorDefault;
    // Object·Class key의 기반 클래스 TypeId다(0이면 Object — 제한 없음, UE BaseClass).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") Guid baseClass;
    // Class key의 기본 클래스 TypeId다(0이면 없음).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") Guid classDefault;
    // Struct key의 struct 형식과 기본값이다(비어 있으면 struct 없는 key — UE DefaultValue,
    // 2.11.1절). 담긴 struct는 강한 참조를 담지 못한다(InstancedStruct 담기 조건).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") InstancedStruct<> structDefault;
};

} // namespace rocks
