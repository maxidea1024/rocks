#pragma once

#include <Core/Result.h>
#include <Meta/TypeSchema.h>

namespace rocks {

struct RuntimeValueOps;

// 묶음(PropertyBag) 칸에 든 값을 그 종류의 C++ 형식 값으로 옮기는 함수다(정적 수명 표 —
// Docs/Design/StateTree/08-ParametersPropertyRef.ko.md 8.2절). 수·enum·참조 멤버는 칸에 정규형으로
// 들어 있어 C++ 형식 값의 주소가 없다. 그래서 값 자리(ValueLocation)를 쓰는 쪽은 지역 값을 하나
// 만들어 load로 읽고 store로 쓴다.
//
// slot은 멤버 값이면 detail::ErasedSlot 주소, 형식 지움 배열(detail::ErasedArray)의 enum 원소면
// int64 주소, 객체 밖 enum 필드의 상자면 FieldValue 주소다. 어느 쪽인지는 표가 정하며
// (MemberValueSlotAccess·EnumElementSlotAccess·EnumBoxSlotAccess) 서로 바꿔 쓰지 않는다.
//
// 사용 예:
//   const ValueSlotAccess& access = *location.SlotAccess();
//   int32 value = 0; // access.native->nativeType이 int32의 키일 때
//   if (auto loaded = access.load(slot, &value); !loaded) { return loaded; }
struct ValueSlotAccess {
    // C++ 형식 값의 연산이다(크기·정렬·생성·소멸). enum은 underlying 정수 형식의 것이다. weak·Soft·
    // Class 참조는 Object 기반 형식의 것이다(대상 클래스가 달라도 배치가 같다).
    const RuntimeValueOps* native = nullptr;
    // 칸 → native 값(이미 만들어 둔 값에 쓴다). Soft 경로 복사가 실패하면 OutOfMemory이고 값은
    // 그대로다. 그 밖은 실패하지 않는다.
    Result<void> (*load)(const void* slot, void* nativeValue) noexcept = nullptr;
    // native 값 → 칸(칸 정규형으로 쓴다). Soft 경로 복사가 실패하면 OutOfMemory이고 칸은
    // 그대로다. 그 밖은 실패하지 않는다.
    Result<void> (*store)(void* slot, const void* nativeValue) noexcept = nullptr;
};

namespace detail {

// 단일 값 멤버(ErasedSlot)의 접근 표다. enumUnderlying은 kind가 Enum일 때 그 enum의 underlying
// 종류(EnumSchema::underlying)이고 그 밖에는 보지 않는다. 칸 안에 C++ 형식 값의 주소가 있는
// 종류(Struct·Name·Text·String)와 묶음에 없는 종류는 null이다.
ROCKS_OBJECTRUNTIME_API const ValueSlotAccess*
MemberValueSlotAccess(ValueKind kind, ValueKind enumUnderlying) noexcept;

// 형식 지움 배열의 enum 원소(int64)의 접근 표다. underlying이 정수 8종이 아니면 null이다.
ROCKS_OBJECTRUNTIME_API const ValueSlotAccess*
EnumElementSlotAccess(ValueKind enumUnderlying) noexcept;

// 형식 지움 단일 값 상자(MakeErasedExternalFieldOps(false) — FieldValue)에 든 enum의 접근 표다.
// store는 상자의 kind·type을 그대로 둔다. underlying이 정수 8종이 아니면 null이다.
ROCKS_OBJECTRUNTIME_API const ValueSlotAccess* EnumBoxSlotAccess(ValueKind enumUnderlying) noexcept;

} // namespace detail

} // namespace rocks
