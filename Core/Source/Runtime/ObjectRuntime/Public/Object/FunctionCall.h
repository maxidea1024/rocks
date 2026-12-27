#pragma once

#include <Base/PlacementNew.h>
#include <Core/Memory/Allocator.h>
#include <Meta/GeneratedType.h>
#include <Object/ContainerValueOps.h>
#include <Object/GeneratedFieldAccess.h>
#include <Object/NameField.h>
#include <Object/ObjectRegistry.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Object/ValueCopy.h>
#include <Platform/Memory.h>

// 리플렉션 함수의 범용 호출이다(ROCKS_FUNCTION — Docs/Design/FunctionReflection.ko.md FD7–FD9, UE
// UObject::ProcessEvent·CallFunctionByNameWithArguments 대응). TypeRegistry::FindFunction이 돌려준
// FunctionHandle(함수 서술·생성 연산과 선언 타입의 lease)로 FunctionCall을 만들고, 인자를 쓰고,
// 대상 handle로 부른 뒤 결과를 읽는다. 호출 frame은 FunctionCall이 할당·생성·소멸한다.
//
// 사용 예:
//   auto function = types.FindFunctionByName(TypeIdOf<SceneComponent>(), "SetMobility");
//   if (!function) { return Result<void>::Failure(function.Error()); }
//   FunctionCall call(allocator, Move(function.Value()));
//   if (auto prepared = call.Prepare(); !prepared) { return prepared; }
//   FieldValue mobility(allocator);
//   mobility.kind = ValueKind::Enum;
//   mobility.type = TypeIdOf<ComponentMobility>();
//   mobility.signedInteger = static_cast<int64>(ComponentMobility::Movable);
//   if (auto set = call.SetArgument(registry, access, 0, mobility); !set) { return set; }
//   if (auto called = call.Invoke(registry, access, component); !called) { return called; }
//   if (call.FunctionError() != ErrorCode::None) { /* 함수 자신의 실패(Result) */ }
namespace rocks {

// 찾은 리플렉션 함수 하나다(이동 전용). 선언 타입의 TypeLease를 쥐어 호출하는 동안 Unregister·모듈
// 회수가 서술·thunk를 무효로 만들지 않는다(RuntimeTypeOps의 module 수명 — FD9).
class FunctionHandle {
public:
    FunctionHandle(TypeLease owner, const FunctionSchema& schema,
                   const RuntimeFunctionOps& ops) noexcept
        : owner_(Move(owner)), schema_(&schema), ops_(&ops) {
    }

    FunctionHandle(FunctionHandle&&) noexcept = default;
    FunctionHandle& operator=(FunctionHandle&&) noexcept = default;
    FunctionHandle(const FunctionHandle&) = delete;
    FunctionHandle& operator=(const FunctionHandle&) = delete;

    const FunctionSchema& Schema() const noexcept {
        return *schema_;
    }

    const RuntimeFunctionOps& Ops() const noexcept {
        return *ops_;
    }

    // 함수를 선언한 클래스·interface의 lease다(호출 대상은 그 클래스이거나 파생, interface 함수면
    // 그 interface를 구현한 클래스의 객체다 — Docs/Design/InterfaceReflection.ko.md IR-D7).
    const TypeLease& Owner() const noexcept {
        return owner_;
    }

private:
    TypeLease owner_;
    const FunctionSchema* schema_;
    const RuntimeFunctionOps* ops_;
};

// 호출 frame 칸 하나의 서술이다: 생성 ParameterSchema와 같은 값 형식(value·element·key — 대상
// TypeId 포함, rocks::Object 대상은 Guid{}), ParameterFlags 중 형식을 가르는 것(ObjectHandle), 칸
// C++ 형식의 크기·정렬, frame 안 offset. 실행 이미지마다 다른 NativeTypeKey를 쓰지 않으므로
// Modular 빌드의 모듈 사이 바인딩에서도 같다.
struct FrameSlotLayout {
    ValueType value{};
    ValueType element{};
    ValueType key{};
    uint32 flags = 0;
    uint32 size = 0;
    uint32 alignment = 0;
    uint32 offset = 0;
};

namespace detail {

// 바인딩 인자 형식의 frame 칸 형식이다(const T&는 T — 생성 frame과 같다).
template <class T>
using BindingSlotType = RemoveCvT<RemoveReferenceT<T>>;

// 참조 대상의 schema TypeId다(rocks::Object 대상은 Guid{} — 생성 schema와 같다).
template <class Target>
constexpr TypeId BindingTargetIdOf() noexcept {
    if constexpr (IsSameV<Target, Object>) {
        return TypeId{};
    } else {
        return TypeIdOf<Target>();
    }
}

// 단일 값 형식 T(컨테이너 아님)의 ValueType이다.
// enum 칸은 생성 헤더가 보이는 리플렉션 enum이어야 한다. enum에는 선언 표지가 없어
// (GeneratedHeaderVisible이 잡지 못한다) 생성 헤더가 빠진 TU는 칸을 Opaque로 보고, 이 판정을
// 담은 inline 배치(FrameLayoutOf·EventOps의 frameLayout)가 TU마다 달라져 링커가 고른 판이 생성
// schema와 어긋난다(ODR — Docs/Design/EventReflection.ko.md ED18).
template <class T>
constexpr ValueType BindingValueTypeOf() noexcept {
    static_assert(!IsEnumV<T> || ReflectedEnumField<T>::Supported,
                  "an enum argument of a reflected function or event must be a reflected enum "
                  "whose generated header is included in this translation unit; include "
                  "<Module/Header.generated.h> of the enum (or of the class that declares the "
                  "event) before this use");
    if constexpr (IsSameV<T, ObjectHandle>) {
        return ValueType{ValueKind::WeakObjectReference, TypeId{}};
    } else if constexpr (WeakReferenceField<T>::Supported) {
        return ValueType{ValueKind::WeakObjectReference,
                         BindingTargetIdOf<typename WeakReferenceField<T>::Target>()};
    } else if constexpr (SoftReferenceField<T>::Supported) {
        return ValueType{ValueKind::SoftObjectReference,
                         BindingTargetIdOf<typename SoftReferenceField<T>::Target>()};
    } else if constexpr (ClassReferenceField<T>::Supported) {
        return ValueType{ValueKind::ClassReference,
                         BindingTargetIdOf<typename ClassReferenceField<T>::Target>()};
    } else if constexpr (FieldValueKind<T>() == ValueKind::Enum ||
                         FieldValueKind<T>() == ValueKind::Struct) {
        return ValueType{FieldValueKind<T>(), TypeIdOf<T>()};
    } else {
        return ValueType{FieldValueKind<T>(), TypeId{}};
    }
}

// frame 칸 형식 T의 서술이다(offset 제외 — 생성 SlotSchema와 같은 value·element·key 규칙).
template <class T>
constexpr FrameSlotLayout BindingSlotLayoutOf() noexcept {
    FrameSlotLayout slot;
    if constexpr (ArrayField<T>::Supported) {
        slot.value = ValueType{ValueKind::Array, TypeId{}};
        slot.element = BindingValueTypeOf<typename ArrayField<T>::Element>();
    } else if constexpr (OptionalField<T>::Supported) {
        slot.value = ValueType{ValueKind::Optional, TypeId{}};
        slot.element = BindingValueTypeOf<typename OptionalField<T>::Inner>();
    } else if constexpr (MapField<T>::Supported) {
        if constexpr (MapField<T>::IsSet) {
            slot.value = ValueType{ValueKind::Set, TypeId{}};
            slot.element = BindingValueTypeOf<typename MapField<T>::Key>();
        } else {
            slot.value = ValueType{ValueKind::Map, TypeId{}};
            slot.element = BindingValueTypeOf<typename MapField<T>::Value>();
            slot.key = BindingValueTypeOf<typename MapField<T>::Key>();
        }
    } else {
        slot.value = BindingValueTypeOf<T>();
    }

    slot.flags = IsSameV<T, ObjectHandle> ? static_cast<uint32>(ParameterFlags::ObjectHandle) : 0u;
    // 칸 FrameSlot<T>의 크기·정렬은 T와 같다(정렬된 byte 저장소).
    slot.size = static_cast<uint32>(sizeof(T));
    slot.alignment = static_cast<uint32>(alignof(T));
    return slot;
}

// 칸 서술이 같은지다(offset 제외 — 값 형식 value·element·key, 형식 flag, 값 ops 크기·정렬). 실행
// 이미지마다 다른 NativeTypeKey를 쓰지 않는다(Docs/Design/EventReflection.ko.md ED5).
ROCKS_OBJECTRUNTIME_API bool SlotDescriptionMatches(const ParameterSchema& parameter,
                                                    const RuntimeValueOps* value,
                                                    const FrameSlotLayout& expected) noexcept;

} // namespace detail

// 호출 하나다(이동·복사 금지 — frame 주소를 쥔다). Prepare가 frame을 할당하고 모든 칸을 기본값으로
// 만든다. 쓰지 않은 인자는 그 형식의 기본값이다. Invoke는 여러 번 부를 수 있다(같은 frame — 인자는
// 남고 결과는 덮어쓴다). 소유 스레드 전용이다.
class ROCKS_OBJECTRUNTIME_API FunctionCall {
public:
    FunctionCall(Allocator& allocator, FunctionHandle function) noexcept
        : allocator_(&allocator), function_(Move(function)) {
    }

    ~FunctionCall() noexcept;
    FunctionCall(const FunctionCall&) = delete;
    FunctionCall& operator=(const FunctionCall&) = delete;
    FunctionCall(FunctionCall&&) = delete;
    FunctionCall& operator=(FunctionCall&&) = delete;

    const FunctionHandle& Function() const noexcept {
        return function_;
    }

    // frame을 할당하고 생성한다(OutOfMemory면 아무것도 남기지 않는다). 두 번 부르면
    // InvalidArgument다.
    Result<void> Prepare() noexcept;

    // 단일 값 매개변수 index에 value를 쓴다(필드 쓰기와 같은 변환·검사 — FD9). struct·컨테이너
    // 매개변수는 InvalidArgument(SetArgumentValue를 쓴다), 범위 밖·준비 전은 InvalidArgument다.
    // 실패하면 칸은 그대로다.
    Result<void> SetArgument(ObjectRegistry& registry, const ObjectAccessContext& access,
                             usize index, const FieldValue& value) noexcept;

    // 매개변수 index에 같은 형식의 값 source를 복사한다(struct·컨테이너 — 값 ops의 copy, 단일 값
    // 칸도 된다). 형식은 칸 서술(값 형식·형식 flag·크기·정렬 — 실행 이미지와 무관하다,
    // EventReflection ED5)로 대조하며 다르면 TypeMismatch다.
    template <class T>
    Result<void> SetArgumentValue(usize index, const T& source) noexcept {
        return SetArgumentDescribed(index, &source,
                                    detail::BindingSlotLayoutOf<detail::BindingSlotType<T>>());
    }

    // 대상 self(static 함수는 null)로 함수를 부른다. 대상 해석 실패(WrongThread·WrongContext·
    // StaleHandle·Destroyed·TypeMismatch·Busy·ShuttingDown)는 그 오류이고, static에 handle을 주거나
    // 인스턴스 함수에 null을 주면 InvalidArgument, 준비 전이면 InvalidArgument다. 함수 자신의
    // 실패(Result 반환)는 성공으로 돌아오고 FunctionError()에 남는다.
    Result<void> Invoke(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle self) noexcept;

    // RPC의 검증 함수(Validate — Docs/Design/GameNetworking 8.10절)를 지금 frame의 인자로 부른다.
    // 결과는 그 함수의 답이고, 검증 함수가 없으면 참이다. 대상은 읽기로 연다. 오류: 준비 전이거나
    // self가 null이면 InvalidArgument, 대상 해석 오류는 Invoke와 같다.
    //
    // 사용 예:
    //   auto allowed = call.Validate(registry, access, turret);
    //   if (allowed && !allowed.Value()) { // 보낸 쪽이 낼 수 없는 값이다
    //   }
    Result<bool> Validate(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle self) const noexcept;

    // 매개변수 index의 칸 주소다(준비 전·범위 밖 null). 받은 인자를 형식에 맞는 직렬화기로 바로
    // 쓰는 쪽(NetReplication)이 쓴다. 칸의 형식은 Function().Schema()의 매개변수 서술이다.
    void* ArgumentSlot(usize index) noexcept;

    // 스크립트 재정의 함수의 기반 C++ 구현을 비가상으로 부른다(Sparks `base.F(...)` — Docs/Design/
    // ScriptRuntime/40-EI10-Plan.ko.md e10-D4·e10-D5). 대상 실제 타입의 대리 연산
    // (RuntimeScriptProxyOps::baseCalls)에서 이 함수 ID의 항목을 찾아 부르므로 가장 가까운 C++
    // 구현에 닿는다(대상 클래스의 C++ 기반이 다시 구현했으면 그것). 대상 해석 오류와 인자 규칙은
    // Invoke와 같고, 항목이 없으면(순수 가상, 재정의 함수가 아님, 대리 없는 타입) Unsupported다.
    Result<void> InvokeBase(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle self) noexcept;

    // 공개 전 객체 self에 함수를 부른다(Registry로 대상을 찾지 않는다). 선언 subobject의 기본값
    // hook이 쓴다: C++ InitSubobjectDefaults가 subobject의 setter를 바로 부르는 것과 같은 자리이고,
    // instancing 모드의 staged 객체와 기록 모드의 Registry 밖 객체에 모두 된다(Docs/Design/
    // FunctionReflection.ko.md FD7). type은 self의 타입이거나 그 기반이다.
    //
    // 오류: static 함수·준비 전 InvalidArgument, type이 함수를 선언한 클래스의 파생이 아님
    // TypeMismatch, 이 호출이 없는 함수(ScriptSetter가 아님) Unsupported. 함수 자신의 실패는
    // Invoke와 같이 성공으로 돌아오고 FunctionError()에 남는다.
    //
    // 사용 예:
    //   auto applied = setter.InvokeUnpublished(*context.Subobject(index), componentType);
    //   if (applied && setter.FunctionError() != ErrorCode::None) {
    //       // setter가 값을 거부했다
    //   }
    Result<void> InvokeUnpublished(Object& self, const TypeLease& type) noexcept;

    // 단일 값 반환을 value에 읽는다(반환이 없거나 struct·컨테이너면 InvalidArgument — ResultValue).
    Result<void> ReadResult(FieldValue& value) const noexcept;

    // 반환 칸이다(T가 반환 형식과 같을 때 — 칸 서술 대조, 아니면·반환 없음·준비 전 nullptr).
    template <class T>
    const T* ResultValue() const noexcept {
        return static_cast<const T*>(ResultDescribed(detail::BindingSlotLayoutOf<T>()));
    }

    // 형식 무관 struct 칸이다(Docs/Design/FunctionReflection.ko.md FD9 개정 6 — C++ 형식을 모르는
    // 호출자, Sparks host). 매개변수 index·반환 칸의 값 형식이 Struct이고 그 TypeId와 native 형식이
    // lease(AcquireValueType(id, TypeKind::Struct))와 같을 때 칸 주소다(아니면·준비 전·범위 밖
    // null — Optional·배열 칸은 받지 않는다). 호출자는 PathTarget::Value(lease, lease.Struct(), 칸,
    // allocator)로 멤버를 경로로 쓰고 읽는다 — allocator는 이 FunctionCall의 allocator여야 한다(칸
    // 안 값과 새 자리 값을 frame 소멸이 그 allocator로 놓는다). Prepare가 칸을 기본값으로 만들어
    // 두므로 쓰지 않은 멤버는 기본값이다. StructResult의 칸은 경로 읽기만 한다(쓰지 않는다).
    //
    // 사용 예:
    //   auto lease = types.AcquireValueType(paramsId, TypeKind::Struct);
    //   void* slot = call.StructArgument(0, lease.Value());
    //   auto written = PathWrite(registry, access,
    //                            PathTarget::Value(lease.Value(), lease.Value().Struct(), slot,
    //                                              allocator),
    //                            countPath, count);
    void* StructArgument(usize index, const TypeLease& lease) noexcept;
    const void* StructResult(const TypeLease& lease) const noexcept;

    // 형식 무관 Optional<struct> 반환 칸이다(Docs/Design/ScriptRuntime/27-EI5i.ko.md 31.1절 i-D5).
    // 반환 칸이 Optional이고 그 내부가 lease의 struct(TypeId와 native 형식)이면 참이다. 이때
    // value는 값이 있으면 내부 struct 주소(StructResult처럼 경로 읽기만 한다), 없으면 null이다.
    // 형식이 다르거나 준비 전이면 거짓이고 value는 null이다.
    //
    // 사용 예:
    //   const void* inner = nullptr;
    //   if (call.OptionalStructResult(lease.Value(), inner) && inner != nullptr) {
    //       // PathTarget::Value(lease.Value(), lease.Value().Struct(), inner, allocator)로 읽는다
    //   }
    bool OptionalStructResult(const TypeLease& lease, const void*& value) const noexcept;

    // 형식 무관 Array 반환 칸이다(Docs/Design/ScriptRuntime/27-EI5i.ko.md 31.4절 i3-D1). 반환 칸이
    // Array이고 배열 보기(RuntimeParameterOps::array)가 있으면 참이고 view·array를 채운다(칸은
    // 읽기만 한다). 아니면(준비 전 포함) 거짓이고 둘 다 null이다.
    bool ArrayResult(const RuntimeArrayView*& view, const void*& array) const noexcept;

    // 형식 무관 Array 매개변수 칸이다(31.6절). 매개변수 index가 Array이고 배열 보기가 있으면 참이고
    // view·array를 채운다. 호출자는 view->reset으로 원소를 만들고 원소마다 값을 쓴다(struct 원소는
    // StructArgument처럼 이 FunctionCall의 allocator로 만든 PathTarget::Value 경로로 쓴다).
    // Prepare가 칸을 빈 배열로 만들어 두므로 쓰지 않으면 빈 배열이다. 아니면(준비 전·범위 밖 포함)
    // 거짓이고 둘 다 null이다.
    //
    // 사용 예:
    //   const RuntimeArrayView* view = nullptr;
    //   void* array = nullptr;
    //   if (call.ArrayArgument(0, view, array) && view->reset(array, count)) {
    //       for (usize index = 0; index < count; ++index) {
    //           auto written = view->writeElement(registry, access, view->elementAt(array, index),
    //                                             values[index], allocator);
    //       }
    //   }
    bool ArrayArgument(usize index, const RuntimeArrayView*& view, void*& array) noexcept;

    // 마지막 Invoke에서 함수가 돌려준 실패 코드다(Result 함수가 아니거나 성공이면 None).
    ErrorCode FunctionError() const noexcept;

private:
    void ClearFunctionError() noexcept;
    Result<void> SetArgumentDescribed(usize index, const void* source,
                                      const FrameSlotLayout& expected) noexcept;
    const void* ResultDescribed(const FrameSlotLayout& expected) const noexcept;
    void Release() noexcept;

    Allocator* allocator_;
    FunctionHandle function_;
    void* frame_ = nullptr;
};

namespace detail {

// 매개변수 칸 형식 T에 FieldValue를 쓴다(RuntimeParameterOps::write — 생성 코드가 형식마다 고른다).
// 참조(ObjectHandle·WeakObjectRef)는 kind ObjectReference·WeakObjectReference를 받고 이 Registry의
// 생존 객체·기대 타입이어야 한다(null 허용). ClassRef는 등록된 클래스·Base 파생, Name은 이
// Registry pool의 토큰이다. 그 밖은 필드 쓰기의 WriteTargetValue 규칙이다.
template <class T>
Result<void> WriteParameter(ObjectRegistry& registry, const ObjectAccessContext& access, void* slot,
                            const FieldValue& value, Allocator& valueAllocator) noexcept {
    T& target = *static_cast<T*>(slot);
    if constexpr (IsSameV<T, ObjectHandle>) {
        if (value.kind != ValueKind::ObjectReference &&
            value.kind != ValueKind::WeakObjectReference) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (!value.reference.IsNull()) {
            if (auto valid =
                    ValidateWeakTarget(registry, access, value.reference, NativeTypeKey<Object>());
                !valid) {
                return valid;
            }
        }

        target = value.reference;
        return Result<void>::Success();
    } else if constexpr (WeakReferenceField<T>::Supported) {
        if (value.kind != ValueKind::ObjectReference &&
            value.kind != ValueKind::WeakObjectReference) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (!value.reference.IsNull()) {
            if (auto valid =
                    ValidateWeakTarget(registry, access, value.reference,
                                       NativeTypeKey<typename WeakReferenceField<T>::Target>());
                !valid) {
                return valid;
            }
        }

        target = T(value.reference);
        return Result<void>::Success();
    } else if constexpr (ClassReferenceField<T>::Supported) {
        if (value.kind != ValueKind::ClassReference) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (auto valid =
                ValidateClassReference(registry, access, value.guid, TypeId{},
                                       NativeTypeKey<typename ClassReferenceField<T>::Target>());
            !valid) {
            return valid;
        }

        return WriteScalarField(target, value, &valueAllocator);
    } else if constexpr (OptionalField<T>::Supported) {
        return AssignOptionalValue(target, value, valueAllocator);
    } else {
        if constexpr (IsSameV<T, Name>) {
            if (value.kind != ValueKind::Name) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            if (auto valid = ValidateNameFieldToken(registry.Names(), value.name, valueAllocator);
                !valid) {
                return valid;
            }
        }

        return WriteScalarField(target, value, &valueAllocator);
    }
}

// weak 참조 칸 T에 staged 객체용 값을 쓴다(RuntimeParameterOps::writeStaged — 대상이 그
// 트랜잭션의 공개 전 객체여도 된다, ValidateStagedWeakTarget).
template <class T>
Result<void> WriteParameterStaged(ConstructionContext& construction, void* slot,
                                  const FieldValue& value, Allocator&) noexcept {
    if (value.kind != ValueKind::ObjectReference && value.kind != ValueKind::WeakObjectReference) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if constexpr (IsSameV<T, ObjectHandle>) {
        if (auto valid = ValidateStagedWeakTarget(construction, value.reference, nullptr); !valid) {
            return valid;
        }

        *static_cast<T*>(slot) = value.reference;
    } else {
        if (auto valid =
                ValidateStagedWeakTarget(construction, value.reference,
                                         NativeTypeKey<typename WeakReferenceField<T>::Target>());
            !valid) {
            return valid;
        }

        *static_cast<T*>(slot) = T(value.reference);
    }

    return Result<void>::Success();
}

// 매개변수·반환 칸 형식 T를 FieldValue로 읽는다(RuntimeParameterOps::read). ObjectHandle은
// ObjectReference 값이다.
template <class T>
Result<void> ReadParameter(const void* slot, FieldValue& value) noexcept {
    const T& source = *static_cast<const T*>(slot);
    if constexpr (IsSameV<T, ObjectHandle>) {
        value.kind = ValueKind::ObjectReference;
        value.reference = source;
        value.present = true;
        return Result<void>::Success();
    } else {
        return CopyFieldValue(source, value);
    }
}

// 생성 호출 frame의 칸 하나다. 값을 정렬된 byte 저장소 맨 앞에 두므로 값 형식이 표준 배치가
// 아니어도(base가 있는 struct, 접근 수준이 섞인 struct) frame은 표준 배치라 offsetof로 칸 위치를
// 정한다. Construct·Destroy는 frame의 생성자·소멸자만 부른다(한 번씩).
template <class T>
struct alignas(T) FrameSlot {
    void Construct(Allocator& allocator) noexcept {
        ::new (static_cast<void*>(bytes)) T(MakeAllocatedValue<T>(allocator));
    }

    void Destroy() noexcept {
        Get().~T();
    }

    T& Get() noexcept {
        return *platform::Launder(reinterpret_cast<T*>(bytes));
    }

    const T& Get() const noexcept {
        return *platform::Launder(reinterpret_cast<const T*>(bytes));
    }

    unsigned char bytes[sizeof(T)];
};

// 생성 호출 frame Frame(allocator를 받는 생성자 — 칸마다 FrameSlot::Construct)을 빈 저장소에
// 만든다(RuntimeFunctionOps::construct).
template <class Frame>
Result<void> ConstructFunctionFrame(void* frame, Allocator& allocator) noexcept {
    ::new (frame) Frame(allocator);
    return Result<void>::Success();
}

// 생성 호출 frame을 소멸한다(RuntimeFunctionOps::destroy).
template <class Frame>
void DestroyFunctionFrame(void* frame) noexcept {
    static_cast<Frame*>(frame)->~Frame();
}

// 칸 형식 T가 FieldValue로 통째 읽고 쓰지 않는 형식(struct·컨테이너)인지다.
template <class T>
constexpr bool IsAggregateParameter() noexcept {
    if constexpr (IsSameV<T, ObjectHandle>) {
        return false;
    } else if constexpr (OptionalField<T>::Supported) {
        return FieldValueKind<typename OptionalField<T>::Inner>() == ValueKind::Struct;
    } else {
        return FieldValueKind<T>() == ValueKind::Struct || ArrayField<T>::Supported ||
               MapField<T>::Supported;
    }
}

// Array 칸 형식 T(Registry 배열 아님)의 정적 보기다(RuntimeParameterOps::array — 31.4절 i3-D1·
// 31.6절).
template <class T>
const RuntimeArrayView& ArrayViewOf() noexcept {
    using Element = typename ArrayField<T>::Element;
    static const RuntimeArrayView view = [] {
        RuntimeArrayView made;
        made.element = &ValueOpsOf<Element>();
        made.size = [](const void* array) noexcept -> usize {
            return static_cast<const T*>(array)->Size();
        };
        made.at = [](const void* array, usize index) noexcept -> const void* {
            return static_cast<const T*>(array)->Data() + index;
        };
        made.reset = [](void* array, usize count) noexcept -> Result<void> {
            T& target = *static_cast<T*>(array);
            target.Clear();
            if (auto reserved = target.TryReserve(count); !reserved) {
                return reserved;
            }

            for (usize index = 0; index < count; ++index) {
                auto pushed =
                    target.TryPushBack(MakeAllocatedValue<Element>(target.GetAllocator()));
                if (!pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        };
        made.elementAt = [](void* array, usize index) noexcept -> void* {
            return static_cast<T*>(array)->Data() + index;
        };
        if constexpr (!IsAggregateParameter<Element>()) {
            made.readElement = &ReadParameter<Element>;
            made.writeElement = &WriteParameter<Element>;
        }

        return made;
    }();
    return view;
}

// 칸 형식 T의 연산표다(생성 코드의 RuntimeFunctionOps::parameters·result 원소).
template <class T>
RuntimeParameterOps ParameterOpsOf() noexcept {
    RuntimeParameterOps ops;
    ops.value = &ValueOpsOf<T>();
    ops.container = ContainerOpsOf<T>();
    if constexpr (!IsAggregateParameter<T>()) {
        ops.write = &WriteParameter<T>;
        ops.read = &ReadParameter<T>;
    }

    if constexpr (ArrayField<T>::Supported) {
        if constexpr (!ArrayField<T>::Registry) {
            ops.array = &ArrayViewOf<T>();
        }
    }

    if constexpr (IsSameV<T, ObjectHandle> || WeakReferenceField<T>::Supported) {
        ops.writeStaged = &WriteParameterStaged<T>;
    }

    return ops;
}

} // namespace detail

} // namespace rocks
