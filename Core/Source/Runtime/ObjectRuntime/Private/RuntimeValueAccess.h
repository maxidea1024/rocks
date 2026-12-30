#pragma once

#include <Object/RuntimeTypeOps.h>
#include <Object/ValueLocation.h>

namespace rocks {

struct FieldSchema;
struct EnumSchema;

namespace detail {

class ErasedStructLayout;

// 필드·멤버 하나의 값 자리 표다(값 자리 풀기 — Docs/Design/StateTree 7.2·8.2·13.2절). 생성 멤버는
// ops만 쓴다. 생성 주소 함수가 없는 값(객체 밖 필드의 상자, 런타임 struct의 멤버 칸)은 아래
// 함수가 상자·칸의 종류를 보고 채운다.
struct RuntimeValueAccess {
    // value·element·elementValue·instancedContent·resize와 bit 함수다.
    RuntimeStructFieldOps ops;
    // 값에 C++ 형식 주소가 없으면 그 접근 표다(그때 ops.value는 null).
    const ValueSlotAccess* slot = nullptr;
    // 배열 원소에 C++ 형식 주소가 없으면 그 접근 표다(그때 ops.elementValue는 null).
    const ValueSlotAccess* elementSlot = nullptr;
    // 형식 지움 컨테이너 상자의 복사다(그 밖은 null).
    ValueContainerCopy erasedCopy = nullptr;
};

// 상자 값의 표를 채운다. field는 상자가 담은 필드(멤버)의 스키마이고, enumeration은 그 대상 enum
// (배열이면 원소의 것 — 없으면 null)이다. 값 자리를 줄 수 없는 상자(형식 지움 Optional, 값 자리
// 표가 없는 host 상자)면 거짓이다. 채운 포인터는 box와 같은 수명이다.
bool DescribeBoxValue(const RuntimeExternalFieldOps& box, const FieldSchema& field,
                      const EnumSchema* enumeration, RuntimeValueAccess& out) noexcept;

// 런타임 struct의 member번째 멤버의 표와 칸 안 자리를 채운다. field·enumeration은 그 멤버의 것이다.
// 값 자리를 줄 수 없는 멤버면 거짓이다. 채운 포인터는 배치와 같은 수명이다.
bool DescribeRuntimeMember(const ErasedStructLayout& layout, usize member, const FieldSchema& field,
                           const EnumSchema* enumeration, RuntimeValueAccess& out,
                           ValueSlotPart& part) noexcept;

} // namespace detail

} // namespace rocks
