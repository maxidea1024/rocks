#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreePropertyRefType.h>
#include <StateTree/StateTreeRefValueType.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class PropertyBag;
class StateTreeExecutionContext;
class TypeRegistry;

namespace detail {

// 종류에 대응하는 매개변수 ref 값 종류다. 매개변수가 담지 못하는 종류는 None이다.
constexpr StateTreeRefValueType StateTreeRefValueTypeOf(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
        return StateTreeRefValueType::Bool;
    case ValueKind::UInt8:
        return StateTreeRefValueType::UInt8;
    case ValueKind::Int8:
        return StateTreeRefValueType::Int8;
    case ValueKind::Int16:
        return StateTreeRefValueType::Int16;
    case ValueKind::UInt16:
        return StateTreeRefValueType::UInt16;
    case ValueKind::Int32:
        return StateTreeRefValueType::Int32;
    case ValueKind::UInt32:
        return StateTreeRefValueType::UInt32;
    case ValueKind::Int64:
        return StateTreeRefValueType::Int64;
    case ValueKind::UInt64:
        return StateTreeRefValueType::UInt64;
    case ValueKind::Float32:
        return StateTreeRefValueType::Float32;
    case ValueKind::Float64:
        return StateTreeRefValueType::Float64;
    case ValueKind::Name:
        return StateTreeRefValueType::Name;
    case ValueKind::Utf8String:
        return StateTreeRefValueType::String;
    case ValueKind::Text:
        return StateTreeRefValueType::Text;
    case ValueKind::Enum:
        return StateTreeRefValueType::Enum;
    case ValueKind::Struct:
        return StateTreeRefValueType::Struct;
    case ValueKind::WeakObjectReference:
        return StateTreeRefValueType::Object;
    case ValueKind::SoftObjectReference:
        return StateTreeRefValueType::SoftObject;
    case ValueKind::ClassReference:
        return StateTreeRefValueType::Class;
    default:
        return StateTreeRefValueType::None;
    }
}

} // namespace detail

// 매개변수로 "값이 있는 자리"를 넘기는 ref다(UE FStateTreeBlueprintPropertyRef — Docs/Design/
// StateTree 8.7절). 상태 매개변수 묶음의 Struct 멤버로 둔다. 연결 상태의 것을 부르는 쪽의 출력·
// 매개변수·ref에 묶으면, Subtree 안의 노드가 자기 StateTreePropertyRef를 그 매개변수에 묶어 그
// 자리를 읽고 쓴다. 가리킬 형식 하나를 값으로 저장한다.
//
// 사용 예(Subtree의 매개변수 Health의 기본값):
//   const StateTreeParameterRef health = StateTreeParameterRef::To<float>();
//   auto set = bag.SetStruct("Health", GeneratedType<StateTreeParameterRef>::Id(), &health);
//
// 가리킬 형식을 에셋에서 고르는 노드는 instance에 이것을 둔다(스크립트 노드 — 13.11절). 값의 형식을
// 컴파일할 때 모르므로 같은 형식의 묶음 멤버와 주고받는다. 형식이 정해진 노드는
// StateTreePropertyRef를 쓴다. 멤버가 노드 instance의 맨 위에 없으면(배열의 원소 등) 묶였는지는
// 노드가 CreateRuntimeNode에서 StateTreeBuildContext::HasBinding으로 본다.
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeParameterRef final {
    ROCKS_GENERATED_BODY()

    // T를 가리키는 ref다. 받는 형식은 매개변수가 담는 단일 값과 그 Array다. enum·struct·참조 대상의
    // 생성 헤더가 보이는 번역 단위에서 쓴다. 연결 상태와 일반 상태의 것은 묶지 않으면 컴파일
    // Error다.
    template <class T>
    static StateTreeParameterRef To() noexcept {
        constexpr StateTreePropertyRefType type = detail::StateTreePropertyRefTypeOf<T>();
        constexpr bool array = type.kind == ValueKind::Array;
        constexpr StateTreeRefValueType value =
            detail::StateTreeRefValueTypeOf(array ? type.element : type.kind);
        static_assert(value != StateTreeRefValueType::None,
                      "A parameter reference can't hold this type");
        StateTreeParameterRef made;
        made.valueType = value;
        made.typeId = array ? type.elementTarget : type.target;
        made.isArray = array;
        return made;
    }

    // To와 같지만 묶지 않아도 된다. 그때 그것을 가리키는 노드 ref의 읽기·쓰기는 NotReady다.
    template <class T>
    static StateTreeParameterRef ToOptional() noexcept {
        StateTreeParameterRef made = To<T>();
        made.optional = true;
        return made;
    }

    // 가리킬 형식이다(valueType이 None이면 빈 형식).
    StateTreePropertyRefType Type() const noexcept;

    // 가리키는 값을 bag의 멤버 property에 복사한다. types는 bag의 형식을 아는 registry다. bag은
    // instance data의 allocator로 만든 것이어야 한다. 오류는 StateTreePropertyRef의 TryRead와 같고,
    // bag에 property가 없으면 InvalidArgument, 형식이 가리킬 형식과 다르면 TypeMismatch다.
    //
    // 사용 예(노드 콜백):
    //   if (auto read = instance->target.TryRead(context, types, bag, desc.id); !read) { ... }
    Result<void> TryRead(StateTreeExecutionContext& context, TypeRegistry& types, PropertyBag& bag,
                         const Guid& property) const noexcept;

    // bag의 멤버 property를 가리키는 자리에 복사한다. 오류는 TryRead와 같고, event를 가리키면
    // Unsupported다. struct나 enum 배열을 쓰다가 할당에 실패하면 앞 원소까지는 바뀌어 있다.
    Result<void> TryWrite(StateTreeExecutionContext& context, TypeRegistry& types,
                          const PropertyBag& bag, const Guid& property) const noexcept;

    // 지금 읽을 자리가 있는지다(UE IsPropertyRefValid). 노드 콜백 안에서만 참이다.
    bool HasValue(StateTreeExecutionContext& context) const noexcept;

    // 가리킬 값의 종류다(UE RefType). isArray면 원소의 종류다.
    ROCKS_PROPERTY(Edit, Category = "Reference")
    StateTreeRefValueType valueType = StateTreeRefValueType::None;
    // enum·struct의 형식 또는 참조의 대상 클래스다(UE TypeObject). 그 밖의 종류는 비운다.
    ROCKS_PROPERTY(Edit, Category = "Reference") Guid typeId;
    // valueType의 Array를 가리킨다(UE bIsRefToArray).
    ROCKS_PROPERTY(Edit, Category = "Reference") bool isArray = false;
    // 묶지 않아도 된다(UE bIsOptional).
    ROCKS_PROPERTY(Edit, Category = "Reference") bool optional = false;
    // template PropertyReferences 번호다. 컴파일이 기본값에 채운다.
    ROCKS_NATIVE() StateTreeIndex16 index;
};

} // namespace rocks
