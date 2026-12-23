#pragma once

#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/ValueSlotAccess.h>

// 값 자리 풀기다(Docs/Design/StateTree/07-PropertyBinding.ko.md 7.2절 — UE property binding의
// FPropertyBindingPath 풀기와 GetAddress 대응). struct 형식 하나의 경로를 컴파일 때 단계 목록으로
// 풀고(ResolveValueLocation), 실행 때 그 단계 목록으로 값 주소를 얻는다(ResolveValueSteps). UE는
// FProperty offset 사슬을 쓰지만 Rocks 리플렉션은 offset을 공개하지 않으므로 단계가 struct 멤버
// 함수표의 값 자리 thunk(RuntimeStructFieldOps::address·element·instancedContent)를 가리킨다.
// 클래스 필드는 ResolveObjectValueLocation이 풀고 ObjectFieldView(Object/ObjectFieldView.h)가 읽기
// 전용 주소를 준다. root가 묶음(PropertyBag) struct거나 묶음 값
// 안으로 내려가면 그다음 단계는 멤버 번호로 칸을 찾는다(Docs/Design/StateTree/
// 08-ParametersPropertyRef.ko.md 8.2절).
//
// 사용 예(컴파일 때 풀고 실행 때 주소를 얻는다):
//   ValueLocation location;
//   auto resolved = ResolveValueLocation(types, instanceType, path, instancedTypes, location);
//   ValueLocationMiss miss;
//   void* value = ResolveValueSteps(location.Steps(), instanceMemory, &miss);
namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class PropertyBagLayout;

// bit 멤버 끝 값의 읽기·쓰기다(bit를 담은 struct 값 주소를 받는다 — RuntimeStructFieldOps::readBit·
// writeBit).
using ValueBitRead = bool (*)(const void* structValue) noexcept;
using ValueBitWrite = void (*)(void* structValue, bool bit) noexcept;

// InstancedStruct 값의 담긴 struct 값 주소와 형식이다(RuntimeStructFieldOps::instancedContent).
using ValueInstancedContent = void* (*)(void* instancedValue, const TypeLease*& type) noexcept;

// Array<E>·정적 배열 값의 index 원소 주소다(범위 밖은 nullptr — RuntimeStructFieldOps::element).
using ValueElementAddress = void* (*)(void* arrayValue, usize index) noexcept;

// Array<E> 값의 원소 수를 바꾼다(RuntimeStructFieldOps::resize).
using ValueArrayResize = Result<void> (*)(void* arrayValue, usize count) noexcept;

// 형식 지움 컨테이너 상자 값을 대상 상자의 형식 그대로 깊은 복사한다(새 상자에 만든 뒤 교환 —
// 실패하면 대상 그대로). 두 상자의 원소·키·값 종류가 같아야 한다(아니면 InvalidArgument).
using ValueContainerCopy = Result<void> (*)(void* target, const void* source) noexcept;

// 런타임 struct(묶음·Sparks struct)의 멤버 칸(detail::ErasedSlot) 안에서 값이 있는 자리다.
enum class ValueSlotPart : uint8 {
    // 칸 자체다 — C++ 형식 값의 주소가 없어 ValueLocation::SlotAccess로 읽고 쓴다.
    Slot,
    // String 값이다.
    Text,
    // struct 값 또는 상자 값(Name·Text·컨테이너)이다.
    Structure
};

// 값 자리 단계의 종류다.
enum class ValueLocationStepKind : uint8 {
    // struct 값 → 멤버 값(member).
    Member,
    // 정적 배열 값 → index 원소(element — 범위는 풀 때 보았다).
    StaticElement,
    // Array<E> 값 → index 원소(element — 범위는 실행 중에 본다, UE IndexArray).
    ArrayElement,
    // InstancedStruct 값 → 담긴 struct 값(instanced — 담긴 형식이 instancedType이나 그 파생이어야
    // 한다, UE IsChildOf).
    Instanced,
    // 묶음 struct 값 → index번 멤버의 칸 안 slotPart 자리(root 단계거나 Bag 단계 바로 뒤). 번호는
    // 그 배치의 것이다 — root면 단계를 푼 배치와 같은 배치의 값에만 쓴다(부르는 쪽이 확인한다).
    RuntimeMember,
    // PropertyBag 값 → 담긴 묶음 struct 값(지금 배치가 bagLayout이어야 한다).
    Bag
};

// 값 자리 단계 하나다. 함수 주소는 등록 사본이 아니라 모듈 정적 thunk(생성 함수표)라 그 모듈이
// 붙어 있는 동안 유효하다. 쓰는 쪽은 단계를 자기 공용 단계 pool에 복사해 {시작, 수}로 가리킨다.
struct ValueLocationStep {
    ValueLocationStepKind kind = ValueLocationStepKind::Member;
    // RuntimeMember 단계의 칸 안 자리다(그 밖은 Slot).
    ValueSlotPart slotPart = ValueSlotPart::Slot;
    // 원소 단계의 index 또는 RuntimeMember 단계의 멤버 번호다(그 밖은 0).
    uint32 index = 0;
    void* (*member)(void* structValue) noexcept = nullptr;
    void* (*element)(void* arrayValue, usize index) noexcept = nullptr;
    void* (*instanced)(void* instancedValue, const TypeLease*& type) noexcept = nullptr;
    // Instanced 단계의 담긴 struct 형식이다(그 밖은 빈 값).
    TypeId instancedType{};
    // Bag 단계의 배치다(그 밖은 null). ValueLocation::InstancedLeases의 lease가 붙잡는다.
    const PropertyBagLayout* bagLayout = nullptr;
};

// 실행 중 값 자리를 얻지 못한 사유다.
enum class ValueLocationMissReason : uint8 {
    None,
    // Array<E> 원소 단계의 index가 범위 밖이다.
    ArrayIndexOutOfRange,
    // InstancedStruct가 비었거나 담긴 형식이 단계 형식(또는 그 파생)이 아니다.
    InstancedTypeMismatch,
    // PropertyBag이 비었거나 단계를 푼 뒤 배치가 바뀌었다.
    BagLayoutMismatch
};

struct ValueLocationMiss {
    ValueLocationMissReason reason = ValueLocationMissReason::None;
    // 실패한 단계의 Steps() 안 번호다(경로 단계 번호가 아니다 — 경로 단계 하나가 단계를 셋까지
    // 낸다).
    usize step = 0;
};

// struct 형식 하나의 경로를 푼 결과다: 단계 목록과 끝 값의 정보, InstancedStruct·PropertyBag
// 단계의 담긴 형식 lease. 컴파일 동안 쓰는 지역 값이다(이동 전용) — 쓰는 쪽은 단계를 복사하고
// lease를 옮겨 쥔다 (InstancedLeases). 단계의 멤버 struct 기록은 root 등록이 붙잡으므로 root
// lease도 쓰는 쪽이 쥔다.
class ROCKS_OBJECTRUNTIME_API ValueLocation {
public:
    ValueLocation() noexcept = default;
    ValueLocation(ValueLocation&&) noexcept = default;
    ValueLocation& operator=(ValueLocation&&) noexcept = default;
    ValueLocation(const ValueLocation&) = delete;
    ValueLocation& operator=(const ValueLocation&) = delete;

    // 빈 경로(struct 통째)를 풀었는지다. 그때 Kind는 Struct, TargetType은 root id, Ops는 null이고
    // 복사는 root의 StructOps로 한다(CanCopy는 StructOps().copy가 있는지).
    bool IsWholeValue() const noexcept {
        return whole_;
    }

    // 끝 값의 종류다(원소 단계로 끝나면 원소 종류, bit 멤버는 Bool).
    ValueKind Kind() const noexcept {
        return kind_;
    }

    // 끝 값의 대상 형식 id다: Enum·Struct·InstancedStruct(Base)는 그 형식, WeakObjectRef·
    // SoftObjectRef·ObjectRef·ClassRef는 기대 대상 클래스(없으면 빈 값), Array·정적 배열 통째는
    // 원소 기준. 그 밖은 빈 값이다.
    TypeId TargetType() const noexcept {
        return targetType_;
    }

    // 끝 값이 컨테이너 통째일 때 내부 값의 종류와 대상 형식이다: Array·정적 배열은 원소, Map은
    // 값, Set은 원소, Optional은 내부 값(그 밖은 Opaque·빈 값).
    ValueKind ElementKind() const noexcept {
        return elementKind_;
    }

    TypeId ElementTargetType() const noexcept {
        return elementTargetType_;
    }

    // 끝 값이 Map 통째일 때 키의 종류와 대상 형식이다(그 밖은 Opaque·빈 값).
    ValueKind KeyKind() const noexcept {
        return keyKind_;
    }

    TypeId KeyTargetType() const noexcept {
        return keyTargetType_;
    }

    // 끝 값이 정적 배열 통째일 때 원소 수 N이다(그 밖은 0).
    uint32 ElementCount() const noexcept {
        return elementCount_;
    }

    // 끝 값이 InstancedStruct(멤버 또는 원소)일 때 담긴 값·형식 함수다(그 밖은 null).
    ValueInstancedContent InstancedContent() const noexcept {
        return instancedContent_;
    }

    // 끝 값이 Array<E> 통째일 때 원소 수를 바꾸는 함수다(원소가 예외 없이 기본 생성되는 배열만 —
    // 그 밖은 null).
    ValueArrayResize ArrayResize() const noexcept {
        return arrayResize_;
    }

    // 끝 값이 Array<E>·정적 배열 통째일 때 원소 주소 함수와 원소 값 연산 표다(StructRefArray·
    // 그 밖은 null — 원소 값 연산 표는 Ops()와 같은 조건이라 ObjectRefArray면 null이다).
    ValueElementAddress ElementAddress() const noexcept {
        return elementAddress_;
    }

    const RuntimeValueOps* ElementOps() const noexcept {
        return elementOps_;
    }

    // 끝 값이 C++ 형식 값의 주소가 없는 묶음 멤버·원소(수·enum·참조)일 때 접근 표다(정적 수명 —
    // 그 밖은 null). 그때 단계 목록은 칸 주소까지이고 Ops()는 접근 표의 native다.
    const ValueSlotAccess* SlotAccess() const noexcept {
        return slotAccess_;
    }

    // 끝 값이 묶음의 enum 원소 Array 통째일 때 원소의 접근 표다(ElementAddress가 칸 주소를 준다 —
    // 그때 ElementOps는 null이다. 그 밖은 null).
    const ValueSlotAccess* ElementSlotAccess() const noexcept {
        return elementSlotAccess_;
    }

    // 끝 값이 묶음의 형식 지움 컨테이너(enum·struct 원소 Array, Name이 아닌 Set, Map) 통째일 때 두
    // 상자 사이의 복사다(그 밖은 null). 이 값은 같은 형식의 C++ 컨테이너와 배치가 다르다. Ops()의
    // copy는 원천 상자의 형식을 옮기므로 배치가 다른 묶음 사이에는 이 함수를 쓴다.
    ValueContainerCopy ErasedCopy() const noexcept {
        return erasedCopy_;
    }

    // 끝 값 형식의 값 연산 표다(정적 수명 — detail::ValueOpsOf. 묶음 struct 멤버의 것은 배치가
    // 소유하므로 root lease를 쥔 동안만 유효하다). 통째 값·bit 멤버와 깊은 복사·무할당 교환이 되지
    // 않는 형식은 null이다.
    const RuntimeValueOps* Ops() const noexcept {
        return ops_;
    }

    // 끝 값을 복사할 수 있는지다(값 연산 표의 copy — bit 멤버는 참, 통째 값은 root
    // StructOps().copy). 거짓이어도 풀기는 성공한다 — binding 쪽이 Error로 바꾼다.
    bool CanCopy() const noexcept {
        return canCopy_;
    }

    // 끝 값이 bit 멤버인지다. 그때 단계 목록은 bit를 담은 struct 값까지이고 ReadBit·WriteBit로
    // 읽고 쓴다.
    bool IsBit() const noexcept {
        return bit_;
    }

    ValueBitRead ReadBit() const noexcept {
        return readBit_;
    }

    ValueBitWrite WriteBit() const noexcept {
        return writeBit_;
    }

    // 끝 필드의 유효 플래그(PropagateFieldFlags)와 첫 단계 멤버의 자기 플래그다(binding 용도 판정 —
    // 7.3절). 통째 값은 0이다.
    uint32 Flags() const noexcept {
        return flags_;
    }

    uint32 RootFieldFlags() const noexcept {
        return rootFieldFlags_;
    }

    Span<const ValueLocationStep> Steps() const noexcept {
        return Span<const ValueLocationStep>(steps_, stepCount_);
    }

    // InstancedStruct·PropertyBag 단계의 담긴 형식 lease다(단계 순서). 쓰는 쪽이 옮겨 쥐어 실행
    // 동안 그 형식 등록을 붙잡는다.
    Span<TypeLease> InstancedLeases() noexcept {
        return Span<TypeLease>(leases_, leaseCount_);
    }

private:
    friend struct ValueLocationBuilder;

    // 멤버 단계·원소 단계·Instanced(또는 Bag) 단계가 경로 단계마다 최대 셋이다.
    static constexpr usize MaxSteps = 3 * MaxPropertyPathSteps;

    ValueLocationStep steps_[MaxSteps];
    usize stepCount_ = 0;
    TypeLease leases_[MaxPropertyPathSteps];
    usize leaseCount_ = 0;
    ValueKind kind_ = ValueKind::Opaque;
    TypeId targetType_{};
    ValueKind elementKind_ = ValueKind::Opaque;
    TypeId elementTargetType_{};
    const RuntimeValueOps* ops_ = nullptr;
    bool canCopy_ = false;
    bool whole_ = false;
    bool bit_ = false;
    ValueBitRead readBit_ = nullptr;
    ValueBitWrite writeBit_ = nullptr;
    uint32 flags_ = 0;
    uint32 rootFieldFlags_ = 0;
    ValueKind keyKind_ = ValueKind::Opaque;
    TypeId keyTargetType_{};
    uint32 elementCount_ = 0;
    ValueInstancedContent instancedContent_ = nullptr;
    ValueArrayResize arrayResize_ = nullptr;
    ValueElementAddress elementAddress_ = nullptr;
    const RuntimeValueOps* elementOps_ = nullptr;
    const ValueSlotAccess* slotAccess_ = nullptr;
    const ValueSlotAccess* elementSlotAccess_ = nullptr;
    ValueContainerCopy erasedCopy_ = nullptr;
};

// root struct 형식의 path를 값 자리로 푼다. instancedTypes는 경로 단계마다 하나(빈 Span 또는 단계
// 수와 같음)이며 InstancedStruct 값으로 끝나는 단계에서 다음 단계가 들어갈 담긴 struct 형식,
// PropertyBag 값으로 끝나는 단계에서 그 묶음 struct 형식(PropertyBag::StructType)이다(UE segment
// InstanceStruct — 마지막 단계와 그 밖의 단계의 항목은 보지 않는다). out은 덮어쓴다(실패하면 비어
// 있다).
//
// 단계 규칙: 멤버 단계는 스키마 멤버를 찾고(selector None), 원소 단계(selector Index)는 정적 배열
// (범위를 여기서 본다)·Array<E>(실행 중에 본다)만, key 단계는 받지 않는다. 다음 단계로 내려가는
// 값은 struct·struct 원소이거나 InstancedStruct(instancedTypes의 형식 — 비지 않은 struct,
// InstancedStruct Base의 파생)·PropertyBag(instancedTypes의 묶음 struct)이다. bit 멤버는 마지막
// 단계만이다. root가 묶음이거나 바로 앞 단계가 묶음이면 fieldId는 서술 id이고, 그 멤버에서는 struct
// 멤버와 struct 원소 안으로만 내려간다.
//
// 오류(failure에 사유와 단계 번호):
//   - root가 struct가 아님: TypeMismatch(NotStruct).
//   - instancedTypes 길이가 다름: InvalidArgument. 단계 수 초과: InvalidArgument(TooDeep).
//   - 없는 멤버: NotFound(UnknownField). 멤버 함수표에 값 자리 thunk가 없음: Unsupported
//     (NoPathAccess).
//   - 배열이 아닌 멤버의 원소 단계: TypeMismatch(NotArray). 정적 배열 범위 밖: InvalidArgument
//     (IndexOutOfRange). 정규형이 아닌 단계(원소 단계가 아닌데 index가 있음 등): InvalidArgument
//     (Syntax). key 단계:
//     Unsupported(NotKeyed).
//   - struct·InstancedStruct·PropertyBag이 아닌 값(Optional·Map·Set·bit 포함) 안으로 내려감:
//     TypeMismatch(NotStruct). InstancedStruct·PropertyBag 형식이 빈 값: NotFound(InstancedEmpty).
//     그 형식이 등록되지 않음: NotFound(NotStruct), struct가 아님: TypeMismatch(NotStruct), Base
//     파생이 아니거나 InstancedStruct에 담을 수 없는 struct(detail::CheckInstancedStructContent):
//     TypeMismatch(StaticTypeMismatch).
ROCKS_OBJECTRUNTIME_API Result<void>
ResolveValueLocation(TypeRegistry& types, const TypeLease& root, PropertyPath path,
                     Span<const TypeId> instancedTypes, ValueLocation& out,
                     PropertyPathFailure* failure = nullptr) noexcept;

// 클래스 classType의 path를 푼다. 첫 단계가 필드 하나이고(배열이면 원소까지), 나머지 규칙은
// ResolveValueLocation과 같다. 단계 목록은 객체가 아니라 그 필드의 값에서 시작한다. 실행 때는
// ObjectFieldView::Value()를 base로 준다. bit 필드면 단계가 없고 ReadBit가 그 base를 받는다. 객체
// 참조 값 안으로는 내려가지 않는다(다른 객체라 따로 푼다). registry는 classType의 것이다.
//
// 오류: classType이 클래스가 아니거나 path가 비면 TypeMismatch(NotStruct), 값 자리를 주지 않는
// 필드(참조 칸·손으로 쓴 thunk·값 자리 표가 없는 객체 밖 필드)는 Unsupported(NoPathAccess)다. 객체
// 밖 필드(Sparks 필드)의 단계는 ObjectFieldView가 여는 상자 값에서 시작한다.
ROCKS_OBJECTRUNTIME_API Result<void>
ResolveObjectValueLocation(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const TypeLease& classType, PropertyPath path,
                           Span<const TypeId> instancedTypes, ValueLocation& out,
                           PropertyPathFailure* failure = nullptr) noexcept;

// 단계 목록을 base(root struct 값)부터 따라 끝 값의 주소를 준다(bit 끝 값은 bit를 담은 struct
// 주소). InstancedStruct에 단계 형식의 파생이 담겼으면 담긴 값의 리플렉션 base 하위 객체로
// 옮긴다(RuntimeStructOps::reflectedBase — offset이 0이 아닐 수 있다). 실행 중 실패는 nullptr이고
// miss(null이 아니면)에 사유와 단계 번호를 쓴다. 할당하지 않는다. 빈 단계 목록은 base다.
ROCKS_OBJECTRUNTIME_API void* ResolveValueSteps(Span<const ValueLocationStep> steps, void* base,
                                                ValueLocationMiss* miss = nullptr) noexcept;

} // namespace rocks
