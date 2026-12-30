#pragma once

#include <Ai/Blackboard/BlackboardKeyType.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

// blackboard key 종류별 값 규칙이다(UE UBlackboardKeyType_*.cpp — Docs/Design/AiRuntime 2.2절,
// Struct는 2.11.1절). 값은 component 값 블록 안 layout offset에 그 종류의 C++ 형식(Struct는 담긴
// struct 값)으로 놓인다.
namespace rocks {

class NamePool;
class TypeLease;
class TypeRegistry;
class World;

namespace blackboard {

// 값을 읽고 설명하는 데 쓰는 World 쪽 문맥이다. world가 null이면 Object 값은 모두 죽은 것으로
// 보고 Struct 값은 비교·설명할 수 없다(Error 로그). allocator는 Struct 값 복사·비교 임시 값의
// 할당기다(component 할당기 — Struct 값을 쓰는 규칙은 null이면 InvalidArgument).
struct ValueContext {
    World* world = nullptr;
    TypeRegistry* types = nullptr;
    NamePool* names = nullptr;
    Allocator* allocator = nullptr;
};

// key 값 크기·정렬(byte)이다. Struct는 담긴 struct의 크기·정렬이고 빈 Struct key는 0·1이다.
usize ValueSize(const BlackboardKeyType& type) noexcept;
usize ValueAlignment(const BlackboardKeyType& type) noexcept;

// 종류의 decorator 시험 종류다(UE GetTestOperation).
BlackboardKeyOperation TestOperation(BlackboardKeyKind kind) noexcept;

// memory에 기본값을 만든다(UE InitializeMemory + 기본값). String·Struct는 allocator를 쓴다.
// 실패하면 memory에 아무것도 만들지 않는다.
Result<void> ConstructDefault(const BlackboardKeyType& type, void* memory,
                              Allocator& allocator) noexcept;

// memory의 값을 소멸한다(String·Struct만 실제로 놓는다).
void DestroyValue(const BlackboardKeyType& type, void* memory) noexcept;

// 지운 값으로 바꾼다(UE Clear — String은 할당을 놓지 않고 비우고, Struct는 기본값으로 되돌린다).
// 실패(Struct 복사의 할당)면 값은 그대로다.
Result<void> ClearValue(const BlackboardKeyType& type, void* memory,
                        const ValueContext& context) noexcept;

// 비었는지다(UE IsEmpty — 2.2절 표, Struct는 struct 기본 생성 값과 같음).
bool IsEmptyValue(const BlackboardKeyType& type, const void* memory,
                  const ValueContext& context) noexcept;

// source 값을 destination에 쓴다(같은 종류 — String의 source는 StringView, Struct의 source는 같은
// struct 형식의 값이다. 형식 대조는 부르는 쪽이 한다). 바뀌었으면 changed가 참이다(UE
// SetValueInMemory의 `!=` — String은 byte 비교, Object는 handle이 다르거나 생사가 다를 때, Struct는
// 늘 참). 실패(String·Struct 할당, 빈 Struct key TypeMismatch)면 destination은 그대로다.
Result<void> AssignValue(const BlackboardKeyType& type, void* destination, const void* source,
                         const ValueContext& context, bool& changed) noexcept;

// 같은 key 설정의 두 값 비교다(UE CompareValues — 2.1절 BlackboardCompare 규칙). Struct 형식
// 대조는 부르는 쪽이 한다.
BlackboardCompare CompareValues(const BlackboardKeyType& type, const void* left, const void* right,
                                const ValueContext& context) noexcept;

// Object 값이 살아 있는지다(handle이 이 World에서 빌려지고 파괴 대기가 아님 — UE weak Get()).
bool IsObjectAlive(const ValueContext& context, ObjectHandle object) noexcept;

// struct 형식 type의 두 값이 같은지다(독립 struct Record byte 같음 — 2.11.1절). 인코딩
// 실패(World·allocator 없음, 할당)는 Error 로그 뒤 거짓이다.
bool SameStructValues(const ValueContext& context, const TypeLease& type, const void* left,
                      const void* right) noexcept;

// 시험이다(UE TestBasicOperation·TestArithmeticOperation·TestTextOperation). 종류가 시험 종류와
// 맞지 않으면 거짓이다.
bool TestBasic(const BlackboardKeyType& type, const void* memory, BasicKeyOperation operation,
               const ValueContext& context) noexcept;
bool TestArithmetic(BlackboardKeyKind kind, const void* memory, ArithmeticKeyOperation operation,
                    int32 intValue, float floatValue) noexcept;
bool TestText(BlackboardKeyKind kind, const void* memory, TextKeyOperation operation,
              StringView text, const ValueContext& context) noexcept;

// 값 설명을 out 끝에 붙인다(UE DescribeValue — 2.2절 표).
Result<void> AppendValueDescription(const BlackboardKeyType& type, const void* memory,
                                    const ValueContext& context, String& out) noexcept;

// 종류 설정 설명을 out 끝에 붙인다(UE DescribeSelf — Object·Class baseClass, Enum enumType,
// Struct struct 이름).
Result<void> AppendTypeDescription(const BlackboardKeyType& type, const ValueContext& context,
                                   String& out) noexcept;

// 시험 인자 설명을 out 끝에 붙인다(UE DescribeArithmeticParam — Int %d, Float %f, Enum 열거자
// 이름).
Result<void> AppendArithmeticParamDescription(const BlackboardKeyType& type, int32 intValue,
                                              float floatValue, const ValueContext& context,
                                              String& out) noexcept;

// enum 값의 열거자 표시 이름(없으면 C++ 이름)이다(UE GetDisplayNameTextByValue). enum·열거자를
// 못 찾으면 거짓이다. text는 TypeRegistry 수명이다.
bool FindEnumeratorName(TypeRegistry* types, const Guid& enumType, int64 value,
                        StringView& text) noexcept;

// 열거자 C++ 이름의 값이다(UE GetValueByName — Docs/Design/AiRuntime 8.4절 Blackboard
// decorator). 못 찾으면 거짓이다.
bool FindEnumeratorValue(TypeRegistry* types, const Guid& enumType, StringView name,
                         int64& value) noexcept;

// 종류 이름이다(BlackboardKeyKind 열거자 — 설명 문자열 `이름 [종류]`).
StringView KindName(BlackboardKeyKind kind) noexcept;

// Name 원문을 out 끝에 붙인다(None은 "None", 읽을 수 없는 토큰은 "(unknown name)").
Result<void> AppendNameText(NamePool* names, Name name, String& out) noexcept;

// Object·Class 설명에 쓰는 타입 이름을 out 끝에 붙인다(0 TypeId는 "None", 없는 타입은
// "(unknown type)").
Result<void> AppendTypeName(TypeRegistry* types, const Guid& type, String& out) noexcept;

} // namespace blackboard

} // namespace rocks
