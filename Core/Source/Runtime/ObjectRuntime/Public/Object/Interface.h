#pragma once

#include <Base/TypeTraits.h>
#include <Core/Result.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <Object/TypeLease.h>

// 리플렉션 interface의 구현 표 계산과 객체 포인터 cast다(Docs/Design/InterfaceReflection.ko.md
// IR-D4·IR-D6 — UE GetInterfaceAddress·Cast<IFoo> 대응). RTTI·dynamic_cast를 쓰지 않고 클래스의
// 구현 표(TypeSchema::interfaces)의 thisOffset을 Object 하위 객체 주소에 더한다.
namespace rocks {

namespace detail {

// detail::AccessBorrowInterface(선언은 Object/ObjectRefs.h)는 Borrow가 가리키는 객체의 interface
// 하위 객체 주소다(ObjectCast의 본문). 검사는 AccessBorrow와 같은 순서(소유 스레드 WrongThread →
// 명시 문맥 WrongContext → 생존·nativeType 대조 → 이 Borrow의 접근 계수 StaleHandle)이고, 슬롯의
// 실제 타입 lease에서 interfaceType 항목을 찾는다. 구현하지 않았거나 스크립트 구현
// (InterfaceImplFlags::ScriptImplemented — C++ 하위 객체가 없다)이면 Success(nullptr)다.

// 객체가 있을 수 없는 가짜 주소다. 모든 정렬(2의 거듭제곱 64KiB 이하)의 배수라 정렬된 C*다.
inline constexpr uptr InterfaceOffsetProbeAddress = uptr{1} << 16;

// C의 Object 하위 객체에서 I 하위 객체까지의 byte 차다(TypeSchema::interfaces의 thisOffset — UE
// VTABLE_OFFSET처럼 객체 없이 가짜 주소에서 static_cast의 주소 보정을 잰다). 데이터 base 사슬과
// interface 사슬이 모두 비가상이라(MetaCompiler RMC3301·RMC3307과 클래스 base 규칙) 보정은
// 메모리를 읽지 않는 상수다. 다중 상속 배치는 컴파일러가 정하므로 손으로 계산하지 않는다. 생성
// 코드(GeneratedType<C>::Schema)가 등록 때 부른다.
//
// 사용 예:
//   const int32 offset = detail::InterfaceThisOffset<User, IUsable>();
template <class C, class I>
int32 InterfaceThisOffset() noexcept {
    static_assert(IsBaseOfV<Object, C> && IsBaseOfV<I, C>,
                  "InterfaceThisOffset needs an Object class C that derives from interface I");
    static_assert(alignof(C) <= InterfaceOffsetProbeAddress,
                  "InterfaceThisOffset probe address must be aligned for C");
    C* object = reinterpret_cast<C*>(InterfaceOffsetProbeAddress);
    const uptr target = reinterpret_cast<uptr>(static_cast<I*>(object));
    const uptr origin = reinterpret_cast<uptr>(static_cast<Object*>(object));
    return static_cast<int32>(static_cast<int64>(target) - static_cast<int64>(origin));
}

// 멤버 함수 포인터 형식에서 클래스를 뺀 모양(함수 형식 — noexcept 포함)과 const 여부다(구현
// override의 시그니처 대조 — SameMemberSignatureV).
template <class T>
struct MemberSignature;

template <class R, class C, class... A>
struct MemberSignature<R (C::*)(A...)> {
    using Type = R(A...);
    static constexpr bool Const = false;
};

template <class R, class C, class... A>
struct MemberSignature<R (C::*)(A...) const> {
    using Type = R(A...);
    static constexpr bool Const = true;
};

template <class R, class C, class... A>
struct MemberSignature<R (C::*)(A...) noexcept> {
    using Type = R(A...) noexcept;
    static constexpr bool Const = false;
};

template <class R, class C, class... A>
struct MemberSignature<R (C::*)(A...) const noexcept> {
    using Type = R(A...) noexcept;
    static constexpr bool Const = true;
};

// 두 멤버 함수가 클래스만 다르고 반환·매개변수·const·noexcept가 같은지다(Docs/Design/
// InterfaceReflection.ko.md IF1c — 구현 클래스의 리플렉션 override와 interface 함수의 대조, 생성
// static_assert RMC3311).
//
// 사용 예:
//   static_assert(detail::SameMemberSignatureV<&IUsable::Use, &User::Use>);
template <auto InterfaceFunction, auto ImplementationFunction>
inline constexpr bool SameMemberSignatureV =
    IsSameV<typename MemberSignature<decltype(InterfaceFunction)>::Type,
            typename MemberSignature<decltype(ImplementationFunction)>::Type> &&
    MemberSignature<decltype(InterfaceFunction)>::Const ==
        MemberSignature<decltype(ImplementationFunction)>::Const;

// object의 I 하위 객체다(내부 경로 — 실제 타입 lease를 이미 쥔 호출 thunk가 쓴다, IF1c). type은
// object의 **실제** 타입 lease여야 한다(기반 lease를 넘기면 파생이 더한 interface를 찾지 못해
// null이 된다 — 그래서 공개하지 않는다, 공개 경로는 ObjectCast). null object·미구현·스크립트
// 구현은 null이다.
template <class I>
I* InterfaceCast(const TypeLease& type, Object* object) noexcept {
    static_assert(GeneratedType<I>::Interface, "InterfaceCast needs a ROCKS_INTERFACE type");
    if (object == nullptr) {
        return nullptr;
    }

    const InterfaceImplSchema* entry = type.FindInterface(GeneratedType<I>::Id());
    if (entry == nullptr ||
        (entry->flags & static_cast<uint32>(InterfaceImplFlags::ScriptImplemented)) != 0) {
        return nullptr;
    }

    return reinterpret_cast<I*>(reinterpret_cast<uint8*>(object) + entry->thisOffset);
}

} // namespace detail

// Borrow가 가리키는 객체를 interface I 포인터로 본다(UE Cast<IFoo>(UObject*) 대응 — Docs/Design/
// InterfaceReflection.ko.md IR-D6). Registry가 객체의 실제 타입 구현 표에서 찾으므로 base 클래스가
// 구현한 interface와 조상 interface도 된다. 메서드 없는 표지 interface도 offset 위치 포인터를
// 준다.
//
// 결과: 구현하면 I 하위 객체 포인터, 구현하지 않았거나 Sparks가 구현한 interface(C++ 하위 객체가
// 없다 — 그 객체는 리플렉션 함수 호출을 쓴다)면 Success(nullptr)다. 반환 포인터의 수명은
// Borrow::Get과 같다(그 Borrow가 살아 있는 동안만, 다른 객체 접근 금지).
// 오류: Borrow::Get과 같다 — 빈 Borrow InvalidArgument, 소유 스레드가 아님 WrongThread, 다른 World
// 문맥 WrongContext, 파괴 요청·회수 뒤 StaleHandle 등.
//
// 사용 예:
//   auto usable = ObjectCast<IUsable>(borrow);
//   if (usable && usable.Value() != nullptr) {
//       usable.Value()->Use();
//   }
template <class I, class T>
Result<I*> ObjectCast(const Borrow<T>& borrow) noexcept {
    static_assert(GeneratedType<I>::Interface, "ObjectCast needs a ROCKS_INTERFACE type");
    auto found = detail::AccessBorrowInterface(borrow.registry_, borrow.handle_, NativeTypeKey<T>(),
                                               GeneratedType<I>::Id());
    if (!found) {
        return Result<I*>::Failure(found.Error());
    }

    return Result<I*>::Success(static_cast<I*>(found.Value()));
}

} // namespace rocks
