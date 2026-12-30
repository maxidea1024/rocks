#pragma once

#include <Base/NumericLimits.h>
#include <Base/PlacementNew.h>
#include <Object/ReferenceLayout.h>
#include <Base/TypeTraits.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/Object.h>

namespace rocks {

class ConstructionContext;
class SubobjectDefaultsContext;

// 런타임 참조 칸이 없다는 표지다(RuntimeFieldOps·RuntimeSubobjectOps::referenceSlot — Docs/Design/
// ExternalFieldStorage.ko.md XF11).
inline constexpr uint32 NoReferenceSlot = NumericLimits<uint32>::Max();
// 손 함수표 타입 하나가 가질 수 있는 런타임 참조 칸 수의 상한이다(XF-D33 — 칸은 지금 선언
// subobject 소유 필드만 쓴다, MaxClassSubobjects와 같다).
inline constexpr uint32 MaxReferenceSlots = 256;
class DelegateHandle;
struct FrameLayout;
class ArchiveWriter;
struct FieldView;
class FieldEncodeContext;
class FieldDecodeContext;
struct RuntimeFieldOps;
struct RuntimeExternalFieldOps;
struct RuntimeStructFieldOps;
struct RuntimeValueOps;
struct RuntimeContainerOps;
struct RuntimeReferenceOwner;
class TypeLease;
struct EditChange;
struct EditQuery;
struct UndoEvent;
class EditCompanions;
class NativeEditDataWriter;
class NativeEditDataReader;
class CookedLevelDataReader;

namespace detail {
// 경로 접근 cursor다(선언·인터페이스는 공개 detail 헤더 Object/PathCursor.h, 구현은
// Private/PropertyPathCursor.cpp — Docs/Design/ReflectionFoundations.ko.md 7.1절).
class PathCursor;

// native 편집 데이터 hook이 선언된 클래스를 멤버 포인터 형식에서 꺼낸다(생성 EditHooks의 짝 검사 —
// Docs/Design/ChangeNotification.ko.md CN-D30: 짝은 같은 클래스가 선언한다). 정의가 없고
// decltype 안에서만 쓴다.
template <class C>
C* NativeEditWriteOwner(Result<void> (C::*)(NativeEditDataWriter&) const noexcept) noexcept;
template <class C>
C* NativeEditReadOwner(Result<void> (C::*)(NativeEditDataReader&) noexcept) noexcept;
} // namespace detail

// 경로 접근(B6) thunk다(Docs/Design/ReflectionFoundations.ko.md 7.1절, 생성 템플릿은
// Object/GeneratedPathAccess.h). 필드 하나에 thunk 하나이며 자기 단계(멤버 주소·원소 index)만
// 처리하고, 경로가 끝나지 않았으면 cursor.Descend(struct 값 주소)로 다음 단계 멤버의 thunk를
// 부른다. 클래스 Struct·Array 필드의 path는 cursor가 소유 객체 주소를 준다. struct 멤버의 path는
// structValue(멤버를 가진 struct 값)를 받는다. void*는 생성 thunk와 경로 라이브러리 사이에서만
// 오가며 공개 API는 handle + PropertyPath(Object/PropertyPath.h)뿐이다. 직접 부르지 않는다.
using FieldPathFunction = Result<void> (*)(const RuntimeFieldOps& self,
                                           detail::PathCursor& cursor) noexcept;
using StructFieldPathFunction = Result<void> (*)(const RuntimeStructFieldOps& self,
                                                 detail::PathCursor& cursor,
                                                 void* structValue) noexcept;

// 필드 codec thunk다(Docs/Design/ReflectionFoundations.ko.md 6.4절, 문맥은 Object/FieldCodec.h).
// encode는 필드 값을 payload에 쓰고 wire tag를 돌려준다. decode는 construction이 nullptr이면 1단계
// (검증·참조 기록·진단, 값을 게시하지 않음), 아니면 2단계(staged 객체에 게시)다. self는 이 thunk를
// 가진 함수표다(같은 표의 read·writeStaged를 쓰는 범용 codec용). encode는 context.StagedSource()가
// 있으면(그래프 로드의 Required 실효 값 검사) handle이 그 트랜잭션의 공개 전 객체이므로 Registry
// Resolve(Reserved 객체는 StaleHandle) 대신 ConstructionContext::Get으로 읽는다(생성 thunk는 그렇게
// 하고, 범용 codec은 readStaged를 쓴다). 2단계 decode가 owner에 값을 쓸 때는 GetForWrite로 얻는다.
// registry는 context.RawSource()가 있을 때(클래스 기본값 레코드 — Registry 밖 임시 인스턴스,
// Docs/Design/RuntimeClassMetadata.ko.md 'A5a 레코드') null이고 handle도 null이다. 생성 thunk는
// 그때 원본 객체에서 멤버를 읽고, 범용 codec은 Unsupported다. 그 밖에는 null이 아니다(null이면
// InvalidArgument).
using FieldEncodeFunction = Result<uint32> (*)(const RuntimeFieldOps& self, ObjectRegistry*,
                                               const ObjectAccessContext&, ObjectHandle,
                                               ArchiveWriter& payload,
                                               FieldEncodeContext& context) noexcept;
using FieldDecodeFunction = Result<void> (*)(const RuntimeFieldOps& self,
                                             ConstructionContext* construction, ObjectHandle,
                                             const FieldView& field,
                                             FieldDecodeContext& context) noexcept;

// 필드 조회 결과를 소유하는 이동 전용 값이다. 문자열도 복제하므로 임시 Borrow의 view를 유출하지
// 않는다. kind와 대응하는 payload만 읽는다. 같은 래퍼의 변경/allocator callback 재진입은 금지다.
// allocator는 값과 진행 중 호출보다 오래 살아야 한다. primitive의 폭 축소는 setter에서 검사한다.
struct FieldValue {
    explicit FieldValue(Allocator& allocator) noexcept : string(allocator), allocator_(&allocator) {
    }

    FieldValue(FieldValue&&) noexcept = default;
    FieldValue& operator=(FieldValue&&) noexcept = default;
    FieldValue(const FieldValue&) = delete;
    FieldValue& operator=(const FieldValue&) = delete;

    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    ValueKind kind = ValueKind::Opaque;
    bool boolean = false;
    // UInt8·UInt16·UInt32·UInt64 값이다.
    uint64 unsignedInteger = 0;
    // Int8·Int16·Int32·Int64 값과 Enum 값(underlying 8종 모두 int64)이다.
    int64 signedInteger = 0;
    float float32 = 0;
    double float64 = 0;
    // Guid·AssetId 값, SoftObjectReference의 asset, ClassReference 값의 클래스 TypeId(0 = null)다.
    Guid guid{};
    // ObjectReference·WeakObjectReference 값의 대상 handle이다(null = ObjectHandle{}).
    ObjectHandle reference{};
    // Utf8String 값, SoftObjectReference의 객체 경로다.
    String string;
    // Digest256 값이다.
    ContentHash digest{};
    // Name 값(실행 중 pool 토큰 — 리플렉션 B9c2)이다. 쓰기는 토큰이 대상 Registry의
    // pool(RegistryOptions::names) 것인지 확인하고(다르면 WrongContext, pool이 없으면 None 말고는
    // Unsupported) 표시 문자열의 내용 규칙(Object/NameField.h)을 본다. 읽기는 토큰을 복사할 뿐
    // 할당하지 않는다(원문은 그 pool의 Acquire로 읽는다).
    Name name{};
    // Text 값이다(리플렉션 B9l — Docs/Design/ReflectionExtensions.ko.md 13절). 노드는 프로세스
    // 수명의 문구 allocator에 있어(Docs/Design/Localization 4.8절) 읽기·쓰기 모두 Clone으로
    // 공유하고, Registry 수명과 무관하다. 비어 있음(IsValid 거짓)도 값이다. 저장은 잎
    // 문구와 조합 문구(Format·숫자·대소문자 이력)를 받고 메타데이터 문구는 encode Unsupported다.
    Text text;
    // Enum 값의 enum 스키마 ID다(B3b).
    TypeId type{};
    // 값이 있는지다(리플렉션 B9e — Docs/Design/ReflectionExtensions.ko.md 6절). Optional<T>
    // 필드(내부가 단일 값·String·Name)는 kind가 내부 종류이고 이 칸이 set 여부다: 읽기는 unset이면
    // false(값 칸은 기본값 — enum이면 type은 그 enum ID), 쓰기는 false면 unset으로 되돌린다(값 칸은
    // 보지 않는다 — enum ID도). 기본은 true라 Optional이 아닌 필드는 이 칸을 신경 쓰지 않아도 된다.
    // Optional이 아닌 필드·배열 원소에 false를 쓰면 InvalidArgument다(unset은 Optional만의 값이다).
    // 생성 읽기·경로 읽기·복원 해석은 이 칸을 늘 정한다(값을 담으면 true — 재사용한 FieldValue에
    // 앞선 unset 읽기의 false가 남지 않는다). 수동 read callback도 같은 규칙을 지킨다.
    //
    // 사용 예(Optional<uint32> 필드를 unset으로):
    //   FieldValue value(allocator);
    //   value.kind = ValueKind::UInt32;
    //   value.present = false;
    bool present = true;

private:
    Allocator* allocator_;
};

class TypeRegistry;
class TypeLease;

namespace detail {

// 필드 쓰기의 바인딩(등록된 원본 스키마 쪽)이다: FieldValue로 쓰는 값 형식(Optional 필드면 내부
// 형식), Optional 필드인지, 읽기 전용 정책.
struct FieldWriteBinding {
    ValueType value{};
    bool optional = false;
    bool readOnly = false;
};

// 필드 쓰기의 실제 대상이다. actual은 대상 객체 스키마의 그 필드, effectiveFlags는 전파된 유효
// 플래그(최상위 필드면 필드 플래그 — B6 경로 쓰기는 바깥 ReadOnly를 전파한다), actualEnum은 그
// 필드의 등록된 enum 스키마(원소 모드면 원소 enum — TypeLease::FieldEnum이 돌려주는 값),
// sourceExpected·targetExpected는 원본·대상 스키마의 참조 기대 타입 lease(null이면 Object — 클래스
// 또는 interface, ScriptRuntime 09-EI2f10 f10-D2), referenced는 non-null 참조 값의 대상 타입 lease,
// element는 원소 모드다: 배열 필드의 원소 하나나 Map 필드의 값 하나(Map은 리플렉션 B9f3)를 쓰며,
// actual은 Array·Map이어야 하고 binding을 actual->element와 대조한다. null 참조는 단일
// 참조·ObjectRefArray 원소 모두 받는다(B5 — 원소 null 허용). null 판정은
// ObjectHandle::IsNull이다(registry 0 또는 generation 0인 비정규 null도 null — 쓰는 쪽이
// ObjectHandle{}로 정규화한다, 7.1절). lease는 호출자가 얻어 쓰기 완료까지 쥔다.
struct FieldWriteTarget {
    const FieldSchema* actual = nullptr;
    uint32 effectiveFlags = 0;
    const EnumSchema* actualEnum = nullptr;
    const TypeLease* sourceExpected = nullptr;
    const TypeLease* targetExpected = nullptr;
    const TypeLease* referenced = nullptr;
    bool element = false;
};

// 원본·대상 스키마의 참조 기대 타입 lease가 값과 무관하게 어긋나는지다(사전 거부 — ScriptRuntime
// 09-EI2f10 f10-D2): 둘 다 클래스면 native 키가 다를 때, 둘 다 interface면 Id가 다를 때 참이다.
// 한쪽이 null(Object)이거나 종류가 섞이면 거짓(값마다 SatisfiesReference로 본다).
ROCKS_OBJECTRUNTIME_API bool ExpectedReferencesDiffer(const TypeLease* source,
                                                      const TypeLease* target) noexcept;

// 필드 쓰기 검증의 한 곳이다(Docs/Design/ReflectionFoundations.ko.md 3.6·5.6·6.4절).
// FieldWriteOperation과 경로 쓰기(B6)가 같이 쓴다. lease를 얻지 않는 순수 검사이며 오류 순서는 값
// 종류(원소 모드면 actual이 Array가 아니어도, Optional 여부가 binding.optional과 다르면)·enum
// ID·참조 대상 타입(TypeMismatch) → aggregate 통째 쓰기(Unsupported — Struct·Array, Optional<값
// struct>, 원소 모드의 struct 원소) → 읽기 전용(Unsupported) → 값 내용(Optional이 아닌 자리의
// present = false·소프트 참조 규칙·선언되지 않은 enum 값 InvalidArgument; 정수 폭 Overflow는
// thunk가 검사한다)이다. Optional 필드(리플렉션 B9e)는 actual->element(내부 형식)와 대조하고
// present = false(unset)면 enum ID와 값 내용을 보지 않는다. 그래프 복원의 staged 쓰기는 이 검사를
// 거치지 않는다(읽기 전용은 복원을 막지 않는다).
//
// 사용 예(B6 경로 쓰기가 배열 원소 하나를 쓸 때):
//   detail::FieldWriteTarget target;
//   target.actual = &field;
//   target.actualEnum = lease.FieldEnum(index);   // 원소 enum
//   target.element = true;
//   if (auto valid = detail::ValidateFieldWrite(binding, target, value); !valid) { ... }
ROCKS_OBJECTRUNTIME_API Result<void> ValidateFieldWrite(const FieldWriteBinding& binding,
                                                        const FieldWriteTarget& target,
                                                        const FieldValue& value) noexcept;

// 컨테이너 필드(Array·Map·Set — Map·Set은 리플렉션 B9f3)의 새 길이를 검사한다(경로 접근의 삽입·
// 크기 변경 — B6, 저장의 MaxElements와 같은 규칙). field가 Array·Map·Set이 아니면 TypeMismatch,
// newLength > field.maxElements면 CapacityExceeded다.
// 로드는 필드별 상한을 걸지 않으므로 이 검사를 거치지 않는다(MaxArrayElements만 — 5.5절).
//
// 사용 예:
//   if (auto fits = detail::ValidateArrayLength(field, array.Size() + 1); !fits) { ... }
ROCKS_OBJECTRUNTIME_API Result<void> ValidateArrayLength(const FieldSchema& field,
                                                         usize newLength) noexcept;

// 배열의 구조 변경 종류다(경로 접근의 원소 삽입·삭제·비우기).
enum class ArrayEdit : uint8 {
    Insert,
    Remove,
    Clear
};

// 컨테이너 구조 변경(배열 원소·Map 항목·Set 원소의 삽입·삭제·비우기 — Map·Set은 리플렉션 B9f3)의
// 검증 한 곳이다(Docs/Design/ReflectionFoundations.ko.md 7.1절). target.actual이 없거나
// Array·Map·Set이 아니면 TypeMismatch, 유효 플래그(target.effectiveFlags —
// 바깥 struct·배열 필드에서 전파된다)가 ReadOnly면 Unsupported다. lease를 얻지 않는 순수 검사다.
// 삽입하는 단일 값 원소 자체는 ValidateFieldWrite(원소 모드)가 따로 검사한다. 고정 길이 배열 같은
// UI 정책(UE EditFixedSize)은 나중에 이 한 곳에 더한다.
//
// 사용 예:
//   detail::FieldWriteTarget target;
//   target.actual = &field;
//   target.effectiveFlags = effectiveFlags;
//   if (auto valid = detail::ValidateArrayEdit(target, detail::ArrayEdit::Clear); !valid) { ... }
ROCKS_OBJECTRUNTIME_API Result<void> ValidateArrayEdit(const FieldWriteTarget& target,
                                                       ArrayEdit edit) noexcept;

// Optional<값 struct> 필드의 기본 값 만들기(EmplaceOptional)·비우기(ResetOptional)의 검증 한
// 곳이다(리플렉션 B9e — Docs/Design/ReflectionExtensions.ko.md 6절). target.actual이 없거나
// Optional<struct>가 아니면 TypeMismatch(단일 값 Optional은 FieldValue::present로 쓴다), 유효
// 플래그(target.effectiveFlags — 바깥 struct·배열 필드에서 전파된다)가 ReadOnly면 Unsupported다.
// lease를 얻지 않는 순수 검사다.
//
// 사용 예:
//   detail::FieldWriteTarget target;
//   target.actual = &field;
//   target.effectiveFlags = effectiveFlags;
//   if (auto valid = detail::ValidateOptionalEdit(target); !valid) { ... }
Result<void> ValidateOptionalEdit(const FieldWriteTarget& target) noexcept;

// InstancedStruct 값의 형 바꾸기(SetInstancedType)·비우기(ClearInstanced)와 PropertyBag 값의 서술
// 바꾸기(SetPropertyBagDescs — 리플렉션 B9n)의 검증 한 곳이다(리플렉션 B9j —
// Docs/Design/ReflectionExtensions.ko.md 11절·28.5절). target.actual이 없거나 그 자리(원소 모드면
// element — Array·정적 배열 원소·Map 값, 아니면 value)가 InstancedStruct·PropertyBag이 아니면
// TypeMismatch, 유효 플래그(target.effectiveFlags — 바깥 struct·배열 필드에서 전파된다)가
// ReadOnly면 Unsupported다. lease를 얻지 않는 순수 검사다(새 타입의 등록·담기 조건·깊이 합은 경로
// 실행기가 본다).
//
// 사용 예:
//   detail::FieldWriteTarget target;
//   target.actual = &field;
//   target.effectiveFlags = effectiveFlags;
//   if (auto valid = detail::ValidateInstancedEdit(target); !valid) { ... }
Result<void> ValidateInstancedEdit(const FieldWriteTarget& target) noexcept;

// weak 참조 값(WeakObjectReference — 리플렉션 B9d1)의 대상을 검사한다(Docs/Design/
// ReflectionExtensions.ko.md 5.1절 쓰기 검증). target이 null(IsNull — 비정규 null 포함)이면 성공,
// 다른 Registry가 발급한 handle이면 WrongContext(ObjectRegistry::OwnsHandle)이고, 아니면
// registry.AcquireType(access, target)으로 생존 객체인지 본다(그 오류 — 회수·재사용 StaleHandle,
// 파괴 요청 Destroyed, 스레드·문맥 오류). 대상이 staticNative(NativeTypeKey<T>, nullptr이면
// Object)의 native 파생이 아니면 TypeMismatch다. 스키마 기대 타입은
// ValidateFieldWrite(FieldWriteTarget::referenced)가 본다. 생성 write thunk(WriteGeneratedField)가
// 대입 전에 부른다 — 수동 함수표는 FieldWriteOperation이 스키마 기대 타입으로 검사한다. lease를
// 쥐지 않는 순수 검사다.
//
// 사용 예:
//   if (auto valid = detail::ValidateWeakTarget(registry, access, value.reference,
//                                               NativeTypeKey<Actor>());
//       !valid) {
//       return valid;
//   }
ROCKS_OBJECTRUNTIME_API Result<void> ValidateWeakTarget(ObjectRegistry& registry,
                                                        const ObjectAccessContext& access,
                                                        ObjectHandle target,
                                                        const void* staticNative) noexcept;

// staged 쓰기의 weak 대상 검사다(ValidateWeakTarget과 같되 그 트랜잭션의 공개 전 객체도 받는다 —
// ConstructionContext::AcquireType, 생성 staged 쓰기 WriteGeneratedStagedField와 같은 규칙).
ROCKS_OBJECTRUNTIME_API Result<void> ValidateStagedWeakTarget(ConstructionContext& construction,
                                                              ObjectHandle target,
                                                              const void* staticNative) noexcept;

// ClassRef 값(ValueKind::ClassReference — 리플렉션 B9d2)의 쓰기 검사다(Docs/Design/
// ReflectionExtensions.ko.md 5.2절 표의 "쓰기"). value가 0(null)이면 성공이고, 아니면
// registry.AcquireRegisteredType(access, value)로 연 클래스가 base(스키마의 Base 클래스 ID — 0이면
// 보지 않는다) 자신이거나 그 파생이고 baseNative(정적 Base의 NativeTypeKey — nullptr이면 보지
// 않는다)의 C++ 파생이어야 한다(판정은 detail::CheckClassReferenceLease, Object/ClassRef.h). 미등록
// NotFound, 클래스가 아닌 레코드(struct·enum)·파생 위반 InvalidArgument, 접근·스레드·종료·재진입
// 오류는 그 오류다. FieldWriteOperation(스키마 base)·생성 write와 staged write thunk(정적
// Base)·경로 쓰기가 값 내용 검사로 부른다(읽기 전용 정책 뒤). Deprecated 클래스 거부는 리플렉션
// B9h2가 더한다. lease를 쥐지 않는 순수 검사다.
//
// 사용 예:
//   if (auto valid = detail::ValidateClassReference(registry, access, value.guid, TypeId{},
//                                                   NativeTypeKey<Pawn>());
//       !valid) {
//       return valid;
//   }
ROCKS_OBJECTRUNTIME_API Result<void> ValidateClassReference(ObjectRegistry& registry,
                                                            const ObjectAccessContext& access,
                                                            TypeId value, TypeId base,
                                                            const void* baseNative) noexcept;

} // namespace detail

// 등록된 필드의 실제 대상 schema, 타입과 값 형식을 검사한다. 쓰기가 성공하면 Notify 필드의
// 구독자에게 알린다(Docs/Design/ChangeNotification.ko.md CN-D10 — 강한 참조 필드는 callback이
// 부르는 SetReference가 handle이 바뀐 때만 알린다). 구독자가 있으면 callback 전에 등록된 read로
// 지금 값을 읽어(value의 allocator로) 같은 값이면 알리지 않는다(CN-D15 — Text는 늘 알린다). 통지의
// 실패는 쓰기 결과를 바꾸지 않는다. 오류 순서는 context·수명, 타입·필드, 전달 값 종류(TypeMismatch
// — enum은 FieldValue::type이 필드의 enum ID와 다를 때도), 읽기 전용(Unsupported), 값 내용(정수 폭
// Overflow·소프트 참조의 null 규칙과 경로 상한·선언되지 않은 enum 값 InvalidArgument, weak 참조는
// 강한 참조와 같은 대상 검사 — 이 Registry의 생존 객체·기대 타입의 파생, ClassRef 값은
// detail::ValidateClassReference — 등록된 클래스이고 스키마 Base의 파생, 미등록 NotFound·그 밖
// InvalidArgument, Name 토큰은 Object/NameField.h의 ValidateNameFieldToken — 이 Registry의 pool이
// 없으면 None 말고 Unsupported, 다른 pool의 토큰 WrongContext, 게시되지 않은 토큰 StaleHandle, 표시
// 문자열 규칙 InvalidArgument)이다. Optional 필드(내부가 단일 값 — 리플렉션 B9e)는 value.kind가
// 내부 종류이고 present = false면 unset으로 되돌린다(값 내용 검사 없음). Optional이 아닌 필드에
// present = false는 InvalidArgument다. aggregate 필드(FieldIsAggregate — Struct·Array·Optional<값
// struct>)는 FieldValue로 통째 쓰지 않으므로 문맥·수명·대상 타입·필드 검사 뒤
// Unsupported다(멤버·원소 단위는 B6 경로 접근). 참조 값의 비정규 null(IsNull인 non-zero handle)은
// null로 정규화한다 — 검증은 null로 하고 callback에는 reference를 ObjectHandle{}로 바꾼 사본(할당
// 없음)을 넘긴다(수동 함수표가 비정규 handle을 저장하지 않게, 7.1절). 이 연산 자체는 encode 고정을
// 쥐지 않는다: 생성 callback(WriteGeneratedField)은 String·Soft 새 값 할당부터 게시까지 스스로
// 고정해 할당 콜백의 재진입 쓰기를 Busy로 막지만, 수동 callback은 그렇지 않으므로 할당하는 수동
// callback은 같은 규칙을 스스로 지킨다. callback 코드 수명은 TypeLease가 보유하는 ModuleLease에
// 종속되므로 이 값을 lease보다 오래 보관하거나 호출하지 않는다.
// 생성 setter thunk다(Docs/Design/ChangeNotification.ko.md CN-D14 — RuntimeFieldOps::setter).
// object(그 필드를 가진 클래스 또는 파생 객체)의 필드에 value(필드 형식 T의 값 — T*)를 setter의
// 규칙으로 넣는다: 같은 값이면 아무것도 하지 않고, 다르면 교환으로 넣은 뒤(사본 없음 — value에는 옛
// 값이 남는다) Apply·통지. 호출자(리플렉션 쓰기의 상자)는 value를 버린다. 생성 코드는
// GeneratedType<C>::SetterOf<&C::field>()의 인라인 thunk다.
using FieldSetterFunction = Result<void> (*)(Object& object, void* value) noexcept;

// 생성 getter thunk다(Docs/Design/ChangeNotification.ko.md CN-D25 — RuntimeFieldOps::getter).
// object(그 필드를 가진 클래스 또는 파생 객체)의 `Getter` 함수 값을 out(상자 안의 필드 형식 값 —
// T*, allocator로 만든 기본 값)에 넣는다: 값 반환은 대입, const 참조 반환은 allocator로 복사,
// `Result<void>(T&)` 모양은 out을 넘긴다. 실패는 그 오류다(out은 정해지지 않는다 — 호출자가
// 버린다). 호출자는 읽기 Borrow·encode 고정·호출자 문맥 실행 scope를 쥔다. 생성 코드는
// GeneratedType<C>::GetterOf<&C::field>()의 인라인 thunk다.
using FieldGetterFunction = Result<void> (*)(const Object& object, void* out,
                                             Allocator& allocator) noexcept;

// 복제 필드의 `OnReplicated` 함수다(Docs/Design/GameNetworking 6.9·6.16절 —
// RuntimeFieldOps::onReplicated). 클라이언트가 받은 값을 object의 필드에 넣은 뒤 부른다.
// previous는 옛 값(필드 형식 T의 값 — const T*)이고 호출 동안만 유효하다. previousOps가 null이면
// 함수가 옛 값을 받지 않으므로 nullptr이어도 된다. 아니면 부르는 쪽이 previousOps로 옛 값의 사본을
// 만들어 둔다(copy는 null이 아니다). 원소별 변경을 받는 함수는 NetApplyContext::Current()의
// elements도 읽는다. 생성 코드는
// GeneratedType<C>::OnReplicatedOf<&C::field>()의 정적 표다.
//
// 사용 예(수동 함수표):
//   static constexpr RuntimeReplicatedHandler Handler{
//       +[](Object& object, const void*) noexcept { static_cast<Door&>(object).OnOpened(); }};
//   ops.onReplicated = &Handler;
struct RuntimeReplicatedHandler {
    void (*call)(Object& object, const void* previous) noexcept = nullptr;
    const RuntimeValueOps* previousOps = nullptr;
};

// ObjectRef 값 하나를 쓰는 thunk다(Docs/Design/GameNetworking 6.17절, Object/OwnedReference.h).
// field는 ObjectRef의 주소이고 owner 객체의 저장소 안이거나 owner.element가 가리키는 원소 안이다.
// 이미 같은 값이면 쓰지 않는다. 오류는 ObjectRegistry::SetReference와 같다.
using RuntimeReferenceAssignFunction = Result<void> (*)(const RuntimeReferenceOwner& owner,
                                                        void* field, ObjectHandle target) noexcept;

class ROCKS_OBJECTRUNTIME_API FieldWriteOperation {
public:
    using Callback = Result<void> (*)(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                                      const FieldValue&) noexcept;

    constexpr FieldWriteOperation() noexcept = default;

    // noexcept 함수 포인터로의 예외 없는 변환만 허용한다. 이 생성자로 직접 변환하여
    // 기존 함수표 aggregate 초기화에 두 번의 암묵적 사용자 정의 변환이 필요하지 않게 한다.
    template <class Callable>
        requires requires(Callable value) {
            { static_cast<Callback>(value) } noexcept;
        }
    constexpr FieldWriteOperation(Callable value) noexcept
        : callback_(static_cast<Callback>(value)) {
    }

    // 쓸 수 있는지다(callback이 있거나, 등록된 객체 밖 필드 — 엔진 dispatcher로 쓴다, XF-D4).
    explicit operator bool() const noexcept;

    Result<void> operator()(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle handle, const FieldValue& value) const noexcept;

private:
    friend class TypeRegistry;

    // 등록된 필드(field — 원본 스키마)의 쓰기 정책을 묶는다. FieldValue로 쓰는 값 형식은 Optional
    // 필드면 내부 형식(element), 아니면 값 형식이다.
    // self는 등록된 복사본(레코드가 소유 — 이 연산과 수명이 같다)이다. 객체 밖
    // 필드(self.external)의 쓰기는 검증 뒤 엔진 dispatcher로
    // 간다(Docs/Design/ExternalFieldStorage.ko.md XF-D4).
    void Bind(TypeRegistry& registry, const void* nativeType, const FieldSchema& field,
              const RuntimeFieldOps& self, FieldSetterFunction setter) noexcept {
        self_ = &self;
        const bool optional = field.value.kind == ValueKind::Optional;
        const ValueType& written = optional ? field.element : field.value;
        registry_ = &registry;
        nativeType_ = nativeType;
        fieldId_ = field.id;
        referencedType_ = written.type;
        valueKind_ = written.kind;
        optional_ = optional;
        aggregate_ = FieldIsAggregate(field);
        readOnly_ = HasFlag(field.flags, FieldFlags::ReadOnly);
        setter_ = setter;
        bound_ = true;
    }

    Callback callback_ = nullptr;
    const RuntimeFieldOps* self_ = nullptr;
    TypeRegistry* registry_ = nullptr;
    TypeId referencedType_{};
    const void* nativeType_ = nullptr;
    Guid fieldId_{};
    ValueKind valueKind_ = ValueKind::Opaque;
    bool optional_ = false;
    bool aggregate_ = false;
    bool readOnly_ = false;
    bool bound_ = false;
    // 이 필드의 생성 setter다(없으면 nullptr — CN-D14). 있으면 쓰기는 callback 대신 setter
    // 경유(상자 — detail::WriteFieldThroughSetter)이고 ReadOnly는 막지 않는다.
    FieldSetterFunction setter_ = nullptr;
};

// 함수는 owner context/handle을 검사하는 generated thunk다. offset이나 raw field 주소를 공개하지
// 않는다. read 실패는 out 불변, write 실패는 해당 필드에 새 값을 게시하지 않는다.
// String commit 뒤 이전 buffer 반환 callback의 논리 파괴는 이미 완료된 성공을 되돌리지 않는다.
// read·writeStaged·readStaged의 self는 이 thunk를 가진 함수표다(encode·decode·path와 같은 모양 —
// 객체 밖 필드의 엔진 dispatcher가 self.external로 host 연산을 찾는다, Docs/Design/
// ExternalFieldStorage.ko.md XF-D4). 생성 thunk와 수동 함수표는 쓰지 않아도 된다.
struct RuntimeFieldOps {
    Guid fieldId{};
    Result<void> (*read)(const RuntimeFieldOps& self, ObjectRegistry&, const ObjectAccessContext&,
                         ObjectHandle, FieldValue&) noexcept = nullptr;
    FieldWriteOperation write;
    Result<void> (*writeStaged)(const RuntimeFieldOps& self, ConstructionContext&, ObjectHandle,
                                const FieldValue&) noexcept = nullptr;
    // 그래프 저장·복원 codec이다. 둘 다 있거나 둘 다 없어야 하고, completeFieldLayout인 타입은
    // Transient가 아닌 모든 필드에 있어야 한다. 수동 함수표는 detail::EncodeThroughFieldValue·
    // DecodeThroughFieldValue(Object/GeneratedFieldCodec.h)를 그대로 쓸 수 있다.
    FieldEncodeFunction encode = nullptr;
    FieldDecodeFunction decode = nullptr;
    // Enum·Struct 필드(또는 Enum·Struct 원소 배열, Map·Set의 값·원소)가 쓰는 C++ 타입의
    // NativeTypeKey다(그 밖의 필드는 nullptr). 등록이 필드의 대상 형식(FieldTargetType — 배열이면
    // 원소)으로 찾은 레코드의 native 키와 같은지 확인한다 — 스키마로 해석한 대상과 정적 thunk의
    // 타입이 어긋나지 않게 한다(어긋나면 TypeMismatch).
    const void* valueNativeType = nullptr;
    // 경로 접근 thunk다(B6 — 생성 코드는 detail::PathClassField). 선택이다(없으면 그 필드 아래 경로
    // 연산은 Unsupported). 생성 코드는 모든 필드에 싣는다(리플렉션 B9i3c0): 게시된 객체의 최상위
    // 단일 값(Optional<단일 값> 포함) 읽기·쓰기는 그래도 read·write 한 경로이고, 단일 값 필드의
    // thunk는 staged 객체의 경로 연산과 Detach·Attach(Object/DetachedPath.h)가 쓴다.
    FieldPathFunction path = nullptr;
    // 공개 전(staged) 객체의 값을 읽는다(선택 — Docs/Design/ObjectFoundations.ko.md 4절). 그래프
    // 로드의 Required 실효 값 검사(적용 뒤·Commit 전)가 수동 함수표의 범용 encode
    // (detail::EncodeThroughFieldValue)로 staged 객체를 읽을 때 read(Registry Resolve — 공개된
    // 객체만) 대신 쓴다. 없으면 Required를 품은 이 필드의 검사가 Unsupported다(그 로드는 rollback).
    // 검사는 로드에 진단 hook이 있을 때만 돌므로 이 Unsupported도 그때만 난다 — 등록은 이 칸이
    // 필요한지 판정할 수 없다(encode thunk가 read를 거치는 범용 codec인지 멤버를 직접 읽는 생성
    // thunk인지 모르고, 생성 코드는 이 칸을 채우지 않는다). 생성 코드는 쓰지 않는다(생성 encode
    // thunk는 멤버를 직접 읽는다). 단일 값 필드만 가질 수 있다 (struct·배열 필드는 등록이
    // InvalidArgument로 막는다). 실패하면 out은 정해지지 않는다. 검사 중 표시가 그 트랜잭션의
    // 쓰기를 막으므로 같은 트랜잭션에 쓰지 않는다.
    //
    // 사용 예(수동 함수표):
    //   ops.readStaged = [](const RuntimeFieldOps&, ConstructionContext& transaction, ObjectHandle
    //   object,
    //                       FieldValue& out) noexcept -> Result<void> {
    //       auto owner = transaction.Get<Mesh>(object);
    //       if (!owner) {
    //           return Result<void>::Failure(owner.Error());
    //       }
    //
    //       out.kind = ValueKind::ObjectReference;
    //       out.reference = owner.Value()->material.Handle();
    //       return Result<void>::Success();
    //   };
    Result<void> (*readStaged)(const RuntimeFieldOps& self, ConstructionContext&, ObjectHandle,
                               FieldValue&) noexcept = nullptr;
    // Map 필드의 키가 Enum일 때 키 enum C++ 타입의 NativeTypeKey다(리플렉션 B9f2 — 그 밖의 필드는
    // nullptr). 등록이 키 형식(FieldKeyType)으로 찾은 enum 레코드의 native 키와 대조한다(어긋나면
    // TypeMismatch — valueNativeType과 같은 규칙). ClassRef 키의 Base·Soft 키의 기대 타입은
    // 레코드를 붙잡지 않으므로(값 자리와 같다) 싣지 않는다.
    const void* keyNativeType = nullptr;
    // 멤버 저장소 thunk다(Docs/Design/ChangeNotification.ko.md CN-D10 — 생성 코드는
    // detail::FieldStorage). object(이 타입 또는 파생 타입의 객체)에서 그 필드 멤버의 주소와 크기를
    // 돌려준다. Registry 참조·컨테이너 API(SetReference·ObjectRefArray·ObjectRefMap·StructRefArray
    // 변경)가 받은 멤버 주소로 통지할 최상위 필드를 찾을 때 쓴다(통지 구독자가 있는 owner만). 참조·
    // 컨테이너를 담을 수 있는 Notify 필드(강한 참조와 aggregate — struct·배열·Map·Set·정적 배열·
    // Optional<struct>)는 필수다(없으면 등록 InvalidArgument). 그 밖은 선택이다(생성 코드는
    // bitfield가 아닌 Notify 필드마다 싣는다).
    //
    // 사용 예(수동 함수표):
    //   ops.storage = [](const Object& object) noexcept -> Span<const uint8> {
    //       const auto& owner = static_cast<const Mesh&>(object);
    //       return Span<const uint8>(reinterpret_cast<const uint8*>(&owner.materials),
    //                                sizeof(owner.materials));
    //   };
    Span<const uint8> (*storage)(const Object& object) noexcept = nullptr;
    // 생성 setter thunk다(Docs/Design/ChangeNotification.ko.md CN-D14 — 생성 코드는
    // GeneratedType<C>::SetterOf<&C::field>(), setter 없는 필드는 nullptr). 있으면 게시된 객체의 이
    // 필드 쓰기(등록된 write·경로 연산 — 최상위 값과 하위 경로 모두)는 최상위 값을 상자로 분리해
    // 같은 연산을 하고 검증한 뒤 이 thunk로 넣는다(ReadOnly는 막지 않는다 — setter가 검증한다).
    // 통지는 setter가 낸다. staged 쓰기·로드는 거치지 않는다. Registry 참조를 담는 필드(강한
    // 참조·참조 원소·참조 struct 대상)에는 둘 수 없고, 상자 경유가 path thunk로 분리·연산하므로
    // path가 있어야 한다(등록 InvalidArgument).
    //
    // 사용 예(수동 함수표 — 교환이 아니라 setter를 부르면 사본이 하나 더 생긴다):
    //   ops.setter = [](Object& object, void* value) noexcept -> Result<void> {
    //       return static_cast<Label&>(object).SetText(*static_cast<const String*>(value));
    //   };
    FieldSetterFunction setter = nullptr;
    // 생성 getter thunk다(Docs/Design/ChangeNotification.ko.md CN-D25 — 생성 코드는
    // GeneratedType<C>::GetterOf<&C::field>(), `Getter` 없는 필드는 nullptr). 있으면 게시된 객체의
    // 이 필드 경로 읽기(최상위 단일 값 포함)·분리는 최상위 값을 이 thunk로 상자에 받아 같은 연산을
    // 한다. setter가 없으면 이 필드의 경로 변경은 getter 값으로 분리한 상자에서 연산해 메모리에
    // 붙인다. read·codec·staged·로드는 거치지 않는다(read는 늘 메모리를 읽는다). setter와 같은 등록
    // 제한이다(Registry 참조를 담는 필드 금지, path 필수 — InvalidArgument).
    //
    // 사용 예(수동 함수표):
    //   ops.getter = [](const Object& object, void* out, Allocator&) noexcept -> Result<void> {
    //       *static_cast<float*>(out) = static_cast<const Label&>(object).ShownScale();
    //       return Result<void>::Success();
    //   };
    FieldGetterFunction getter = nullptr;
    // 이 필드의 `Apply` 함수를 부르는 thunk다(Docs/Design/ChangeNotification.ko.md CN-D13·CN-D19 —
    // 생성 코드는 `ROCKS_PROPERTY(Apply = "Method")` 필드마다, 없으면 nullptr). setter 없는
    // 되쓰기(Interactive 취소·undo)가 값을 놓은 뒤 부른다(setter 경유 쓰기는 setter가 부른다).
    void (*apply)(Object& object) noexcept = nullptr;
    // 컨테이너 필드(Array·Map·Set·정적 배열·Optional)의 값 연산이다(Docs/Design/GameNetworking
    // 6.16절, Object/ContainerValueOps.h). 복제 필드(FieldSchema::net)만 채운다. 연산이 없는
    // 형식은 nullptr이고 복제 schema가 Unsupported로 거부한다.
    const RuntimeContainerOps* container = nullptr;
    // 이 필드의 `OnReplicated` 함수다(없으면 nullptr). 복제 필드만 가진다(등록 InvalidArgument).
    // 정적 수명이며 등록이 복사하지 않는다.
    const RuntimeReplicatedHandler* onReplicated = nullptr;
    // 강한 참조 필드(ObjectRef)를 쓰는 thunk다. 복제 필드만 채운다.
    RuntimeReferenceAssignFunction assignReference = nullptr;
    // 객체 밖 필드의 host 연산이다(Docs/Design/ExternalFieldStorage.ko.md XF-D1 — null이면 객체 안
    // 필드). 있으면
    // read·write·writeStaged·readStaged·encode·decode·path·storage·setter·getter·apply·container·
    // onReplicated·assignReference는 비어 있어야 하고(등록 InvalidArgument), 등록이 값 단위 칸을
    // 엔진 dispatcher로 채운다. 가리키는 표와 그 context의 수명은 host가 이 함수표의 revision이
    // retire될 때까지 지킨다(module lease와 같은 규칙 — 등록은 표를 복사하지 않는다).
    const RuntimeExternalFieldOps* external = nullptr;
    // 런타임 참조 칸 번호다(Docs/Design/ExternalFieldStorage.ko.md XF-D35 — 칸 필드는
    // MakeReferenceSlotFieldOps가 만든다, 그 밖 필드는 NoReferenceSlot). 칸 필드는 ObjectReference
    // 단일 값이고 번호는 그 타입의 referenceSlotCount보다 작으며 칸마다 필드 하나다(등록
    // InvalidArgument).
    uint32 referenceSlot = NoReferenceSlot;

    // 칸을 이 함수표를 self로 넘겨 부른다(칸이 비었으면 InvalidArgument — 호출자 편의).
    Result<void> Read(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle handle, FieldValue& out) const noexcept {
        return read ? read(*this, registry, access, handle, out)
                    : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> WriteStaged(ConstructionContext& construction, ObjectHandle handle,
                             const FieldValue& value) const noexcept {
        return writeStaged ? writeStaged(*this, construction, handle, value)
                           : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> ReadStaged(ConstructionContext& construction, ObjectHandle handle,
                            FieldValue& out) const noexcept {
        return readStaged ? readStaged(*this, construction, handle, out)
                          : Result<void>::Failure(ErrorCode::InvalidArgument);
    }
};

inline FieldWriteOperation::operator bool() const noexcept {
    return callback_ != nullptr || (bound_ && self_ != nullptr && self_->external != nullptr);
}

// 리플렉션 enum 등록의 실행 정보다(TypeRegistry::RegisterEnum). nativeType은 NativeTypeKey<E>()이며
// Enum 필드의 valueNativeType과 대조한다. 동적 모듈이 등록하면 module로 그 키(정적 객체 주소)의
// 수명을 유지한다.
struct RuntimeEnumOps {
    const void* nativeType = nullptr;
    ModuleLease module;
};

class TraceVisitor;

// 리플렉션 struct 멤버의 codec thunk다(Docs/Design/ReflectionFoundations.ko.md 4.6절, 문맥은
// Object/FieldCodec.h). encode는 structValue(멤버를 가진 struct 값)의 멤버를 out에 쓰고 wire tag를
// 돌려준다. decode는 세 방식이다: 검증(construction·structValue null — 값에 손대지 않는다),
// 관찰(construction null, structValue = scratch 임시 값 — 직접 쓴다), 적용(둘 다 non-null — owner
// 객체 안의 struct 주소이며 참조 멤버는 construction으로 연결한다).
using StructFieldEncodeFunction = Result<uint32> (*)(const RuntimeStructFieldOps& self,
                                                     const void* structValue, ArchiveWriter& out,
                                                     FieldEncodeContext& context) noexcept;
using StructFieldDecodeFunction = Result<void> (*)(const RuntimeStructFieldOps& self,
                                                   ConstructionContext* construction,
                                                   ObjectHandle owner, void* structValue,
                                                   const FieldView& field,
                                                   FieldDecodeContext& context) noexcept;

// struct 멤버 하나의 함수표다. valueNativeType은 Enum·Struct 멤버(또는 Enum·Struct 원소 배열
// 멤버의 원소, Map·Set 멤버의 값·원소)가 쓰는 C++ 타입의 NativeTypeKey다(그 밖은 nullptr — 등록이
// 대상 레코드의 native 키와 대조한다). path는 경로 접근 thunk다(B6, 선택 — 생성 코드는
// detail::PathStructMember. 없으면 이 멤버로 들어가는 경로 연산은 Unsupported).
struct RuntimeStructFieldOps {
    Guid fieldId{};
    StructFieldEncodeFunction encode = nullptr;
    StructFieldDecodeFunction decode = nullptr;
    const void* valueNativeType = nullptr;
    StructFieldPathFunction path = nullptr;
    // Map 멤버의 키가 Enum일 때 키 enum의 NativeTypeKey다(리플렉션 B9f2 — RuntimeFieldOps::
    // keyNativeType과 같은 규칙, 그 밖은 nullptr). 생성 코드는 detail::StructFieldOps가 채운다.
    const void* keyNativeType = nullptr;
    // thunk 문맥이다(Docs/Design/ExternalFieldStorage.ko.md XF-D25 — 런타임 struct 멤버는 배치
    // 주소: 값이 없는 검증 decode가 멤버를 찾는다). 생성 코드는 null이다.
    const void* context = nullptr;
    // 값 자리 thunk다(Docs/Design/StateTree/07-PropertyBinding.ko.md 7.2절 — 값 자리 풀기
    // Object/ValueLocation.h가 쓴다). 생성 코드와 수동 시험은 detail::StructFieldOps가 채우고, 수동
    // 함수표·런타임 struct 멤버(배치 문맥)는 비워도 된다 — 그 멤버로 들어가는 값 자리 풀기가
    // Unsupported(NoPathAccess)다.
    //   - address: struct 값 안 이 멤버의 주소다. bit 멤버는 null이다(readBit·writeBit).
    //   - value: 멤버 형식의 값 연산 표(detail::ValueOpsOf — 정적 수명)다. 깊은 복사와 무할당
    //   교환이
    //     모두 되는 형식만 채운다(강한 참조·Registry 컨테이너·복사 의미가 없는 NATIVE 멤버를 담은
    //     형식은 null — 경로 Detach와 같은 조건).
    //   - element: Array<E>·정적 배열 멤버의 원소 주소다(index가 범위 밖이면 nullptr).
    //   ObjectRefArray의
    //     원소는 ObjectRef<T>와 배치가 같은 handle 칸이며 읽기만 한다(쓰기는 Registry API로만 —
    //     elementValue가 null이라 값 복사의 대상이 되지 않는다). StructRefArray는 null이다.
    //     elementValue는 그 원소 형식의 값 연산 표다(value와 같은 조건).
    //   - instancedContent: InstancedStruct 멤버(또는 원소가 InstancedStruct인 배열 멤버의 원소)
    //     값에서 담긴 struct 값 주소와 형식 lease를 준다(비어 있으면 nullptr이고 type은 빈 lease를
    //     가리킨다).
    //   - readBit·writeBit: bit 멤버(uint8 x : 1)의 읽기·쓰기다(struct 값 주소를 받는다).
    //   - resize: Array<E> 멤버 값의 원소 수를 바꾼다(늘어난 원소는 기본값, 줄면 뒤 원소 소멸,
    //     실패하면 값 그대로 — 배열의 allocator). 원소가 예외 없이 기본 생성되는 Array<E>만이고
    //     정적 배열·Registry 컨테이너는 null이다(binding 배열 승격 — 같은 문서 7.7절).
    void* (*address)(void* structValue) noexcept = nullptr;
    const RuntimeValueOps* value = nullptr;
    void* (*element)(void* arrayValue, usize index) noexcept = nullptr;
    const RuntimeValueOps* elementValue = nullptr;
    void* (*instancedContent)(void* instancedValue, const TypeLease*& type) noexcept = nullptr;
    bool (*readBit)(const void* structValue) noexcept = nullptr;
    void (*writeBit)(void* structValue, bool bit) noexcept = nullptr;
    Result<void> (*resize)(void* arrayValue, usize count) noexcept = nullptr;
    // 컨테이너 멤버의 값 연산이다(Docs/Design/GameNetworking 6.16절 — RuntimeFieldOps::container와
    // 같은 규칙). 복제 필드가 담는 struct의 직렬화기가 쓴다. detail::StructFieldOps가 채운다.
    const RuntimeContainerOps* container = nullptr;
    // 강한 참조 멤버(ObjectRef)를 쓰는 thunk다. detail::StructFieldOps가 채운다.
    RuntimeReferenceAssignFunction assignReference = nullptr;
};

// struct·클래스의 옛 버전 Record를 현재 버전으로 올린다(RuntimeStructOps::migrate·
// RuntimeTypeOps::migrate — Docs/Design/Prefab/27-Pf7g0ClassMigrate.ko.md G1·G2).
//
// 계약: sourceRecord는 type·sourceVersion Record이고, 결과는 전달 allocator로 만든 type·
// targetVersion Record다(ObjectGraphMigration과 같다). type은 저장된 Record의 TypeId다 — native
// 파생 노드면 파생 ID이고 결과 envelope도 그 ID여야 한다. 전역 상태·Registry를 읽지 않는 순수
// 함수이며 아무 스레드에서나 불린다(graph 1단계는 Validate 스레드). 실패는 그 로드의 실패이고,
// 로드는 결과를 신뢰하지 않고 envelope·TLV를 다시 검사한다.
//
// prefab override 문맥(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md M9)에서도 불린다. 그때
// sourceRecord는 override 항목만 담은 부분 Record다.
//   - 참조 값(U32)은 prefab 주소 번호다(graph 로드에서는 노드 번호). 값으로만 옮기고 해석하지
//     않는다.
//   - 없는 필드는 "모름"(원형 값)이다. 기본값이 아니다. 없는 필드에서 값을 만들지 않는다(만들면
//     그 값이 원형의 올바른 값을 덮는다).
//
// 사용 예(v1의 옛 필드를 새 ID로 옮기는 클래스 — ROCKS_CLASS(Version = 2)):
//   static Result<Array<uint8>> Migrate(Allocator& allocator, TypeId type, uint32 from,
//                                       uint32 to, Span<const uint8> record) noexcept;
using RecordMigration = Result<Array<uint8>> (*)(Allocator&, TypeId type, uint32 sourceVersion,
                                                 uint32 targetVersion,
                                                 Span<const uint8> sourceRecord) noexcept;

// Trace 호출 동안만 유효한 방문자다. 보관하거나 다른 스레드에 전달하지 않는다.
// 객체가 가진 모든 강한 ObjectRef를 빠짐없이 Visit해야 한다. WeakObjectRef는 방문하지
// 않는다(WeakObjectRef PROPERTY 포함 — 생성 Trace는 weak 필드·원소를 방문하지 않는다,
// Docs/Design/ReflectionExtensions.ko.md 5.1절).
//
// 방문자는 두 방식이다(Trace 코드는 어느 쪽인지 모르고 Visit만 부른다).
// - 간선마다: VisitFn을 간선마다 그대로 부른다(null 포함). 간선마다 상태를 바꾸는 소비자(Commit
//   검증·관찰자 집계·시험의 기록)가 쓴다.
// - 배치: null이 아닌 handle을 방문 순서대로 내부 버퍼(BatchCapacity개)에 쌓고, 가득 차면 FlushFn에
//   한꺼번에 넘긴다. Trace가 끝나면 visitor를 만든 쪽이 Flush()로 남은 간선을 넘긴다(넘기지 않으면
//   간선이 빠진다). 간선당 간접 호출이 없어 GC marker가
//   쓴다(Docs/Design/GarbageCollectionScale.ko.md GC-S1). FlushFn은 handle 배열과 개수를 받으며
//   배열은 그 호출 동안만 유효하다.
//
// 사용 예(배치):
//   TraceVisitor visitor(&state, &MarkBatch);
//   ops.trace(object, visitor);
//   visitor.Flush();
class TraceVisitor {
public:
    using VisitFn = void (*)(void*, ObjectHandle) noexcept;
    using FlushFn = void (*)(void*, const ObjectHandle*, uint32) noexcept;

    static constexpr uint32 BatchCapacity = 256;

    TraceVisitor(void* state, VisitFn visit) noexcept : state_(state), visit_(visit) {
    }

    TraceVisitor(void* state, FlushFn flush) noexcept : state_(state), flush_(flush) {
    }

    TraceVisitor(const TraceVisitor&) = delete;
    TraceVisitor& operator=(const TraceVisitor&) = delete;

    void Visit(ObjectHandle handle) noexcept {
        if (flush_ == nullptr) {
            visit_(state_, handle);
            return;
        }

        if (handle.IsNull()) {
            return;
        }

        batch_[count_++] = handle;
        if (count_ == BatchCapacity) {
            Flush();
        }
    }

    template <class Ref>
    void Visit(const Ref& reference) noexcept {
        Visit(reference.Handle());
    }

    // 배치 방식에서 쌓인 간선을 FlushFn에 넘기고 버퍼를 비운다(비었거나 간선마다 방식이면 무동작).
    void Flush() noexcept {
        if (count_ != 0) {
            const uint32 count = count_;
            count_ = 0;
            flush_(state_, batch_, count);
        }
    }

private:
    void* state_;
    VisitFn visit_ = nullptr;
    FlushFn flush_ = nullptr;
    uint32 count_ = 0;
    ObjectHandle batch_[BatchCapacity];
};

// 리플렉션 struct 등록의 실행 정보다(TypeRegistry::RegisterStruct, 4.6절). construct·destroy는
// struct hook 관찰용 임시 값을 만들고 없앤다(필수). trace는 참조 struct(ObjectRef·ObjectRefArray·
// StructRefArray 멤버가 있는 — Transient 포함, 중첩 struct 포함 — struct)에만 있어야 하고 생성
// Trace는 모든 배열 멤버에 detail::TraceArrayField를 부른다. trace는 GeneratedType<S>::Trace와 같은
// 간선을 방문해야 한다: 관찰자 Registry는 StructRefArray 원소를 떼어 낼 때 이 trace로, Commit·
// Discard는 소유자 Trace 안의 GeneratedType<S>::Trace로 세므로 둘이 다르면 계수가 어긋난다(생성
// 코드는 trace를 GeneratedType<S>::Trace로 만든다). migrate는 선택이며 타입이 자기 옛
// 버전을 올린다(로드 옵션 override가 먼저다). requiresWorldOnlyOwner는 생성 형질(NATIVE 멤버의
// WorldOnly 요구)이다. fields는 스키마 필드와 1:1이며 등록이 스키마 순서로 깊게 복사한다. 동적
// 모듈이면 module로 코드 수명을 유지한다. 등록된 레코드의 StructOps()에서 module은 비어 있고(수명은
// lease의 Ops().module이 쥔다) requiresWorldOnlyOwner는 멤버 struct에서 전파된 값이다.
struct RuntimeStructOps {
    usize size = 0;
    usize alignment = 0;
    const void* nativeType = nullptr;
    void (*construct)(void*, Allocator&) noexcept = nullptr;
    void (*destroy)(void*) noexcept = nullptr;
    void (*trace)(const void*, TraceVisitor&) noexcept = nullptr;
    RecordMigration migrate = nullptr;
    bool requiresWorldOnlyOwner = false;
    ModuleLease module;
    Span<const RuntimeStructFieldOps> fields;
    // 깊은 복사다(리플렉션 B9i3c0 — Docs/Design/ReflectionExtensions.ko.md 10.2절, UE
    // UScriptStruct::CopyScriptStruct 대응): destination(살아 있는 S 값)을 source의 깊은 복사로
    // 바꾼다. 새 값은 allocator로 따로 다 만든 뒤 무할당 이동으로 넣으므로 실패하면(OutOfMemory 등)
    // destination·source 모두 그대로다. 생성 코드는 GeneratedType<S>::CopyValue(PROPERTY·NATIVE
    // 멤버 모두)를 싣고, 복사할 수 없는 멤버(ObjectRef·Registry 컨테이너·복사 의미가 없는 NATIVE
    // 타입)가 있으면 null이다. 수동 함수표는 null이어도 된다(그 struct의 분리된 값 연산이
    // Unsupported).
    Result<void> (*copy)(void* destination, const void* source,
                         Allocator& allocator) noexcept = nullptr;
    // 두 S 값의 내용을 무할당·무실패로 맞바꾼다(MakeRuntimeStructOps — S가 nothrow 이동 생성·대입을
    // 가지면 채운다, 아니면 null). 버퍼는 각자의 allocator와 함께 옮겨 간다.
    void (*swap)(void* first, void* second) noexcept = nullptr;
    // struct 검증 hook이다(Docs/Design/CurveData/README.ko.md 9.1절 — `static Result<void>
    // Validate(const S&) noexcept`를 선언한 struct만 채운다, MetaCompiler 감지). 리플렉션
    // 경로(graph decode·대입 묶음·JSON import·경로 쓰기)가 바뀐 값을 게시하기 전에 S 값 하나를
    // 검증한다. 계약: 할당하지 않고 전역 상태·Registry를 읽지 않는 순수 함수이고 아무 스레드에서나
    // 불린다. 값을 고치지 않는다. 결과는 Success 또는 InvalidArgument다(생성 thunk가 다른 오류를
    // InvalidArgument로 바꾼다). 강한 참조를 담은 struct는 hook을 가질 수 없다(등록이
    // InvalidArgument로 거부한다 — hook struct는 언제나 통째로 복사해 검증할 수 있는 값이다).
    Result<void> (*validate)(const void* value) noexcept = nullptr;
    // S 값 트리 전체의 검증이다: 멤버(base 하위 객체 먼저, 그다음 PROPERTY 멤버 순서 — Array·정적
    // 배열 원소·Optional 내부·Map 키와 값·InstancedStruct 내용 포함) 안의 hook 있는 struct를
    // 안쪽부터 검증하고 마지막에 S 자신의 validate를 부른다. 트리 어디에도 hook이 없으면
    // null이다(InstancedStruct 멤버가 있으면 담긴 타입이 정해지지 않으므로 채운다). 같은 계약이고
    // 첫 거부에서 멈춘다.
    Result<void> (*validateTree)(const void* value) noexcept = nullptr;
    // 문맥이 필요한 생성이다(C++ 형식 없는 런타임 struct — Docs/Design/ExternalFieldStorage.ko.md
    // 21절 XF-D22): 있으면 Core는 construct 대신 constructWith(storage, allocator,
    // constructContext)를 부른다(detail::ConstructValue). 그때 construct는
    // detail::ConstructWithoutContext(Fatal)여야 한다 — 문맥 없는 직접 호출이 조용히 틀리지 않게.
    // 런타임 생성은 할당할 수 있어 실패(OutOfMemory)를 돌려준다 — 실패하면 storage는 빈 저장소다.
    // 생성 코드는 비워 둔다.
    Result<void> (*constructWith)(void*, Allocator&, const void* context) noexcept = nullptr;
    const void* constructContext = nullptr;
    // S 값 안의 리플렉션 base(사슬의 어느 단계든) 하위 객체 주소다: target이 S 자신이면 value, S의
    // 리플렉션 base 사슬에 있으면 그 하위 객체 주소(C++ 형 변환 — 빈 비리플렉션 base 때문에
    // offset이 0이 아닐 수 있다), 아니면 nullptr. 파생 struct를 담은 InstancedStruct에서 base
    // 형식의 멤버 값 자리를 쓸 때 쓴다(Object/ValueLocation.h —
    // Docs/Design/StateTree/07-PropertyBinding.ko.md 7.2절). 생성 코드가
    // 채운다(GeneratedType<S>::ReflectedBaseValue). 수동 함수표는 null이어도 된다 — 그 형식을 파생
    // 값으로 담은 InstancedStruct의 base 값 자리 풀기가 실행 중 miss다.
    void* (*reflectedBase)(void* value, TypeId target) noexcept = nullptr;
};

// 필드·멤버 값 하나의 타입 무관 연산 표다(리플렉션 B9i3c0 — Docs/Design/ReflectionExtensions.ko.md
// 10.2절, UE FProperty::InitializeValue·CopyCompleteValue·DestroyValue 대응). C++ 타입마다
// detail::ValueOpsOf<T>()(Object/ValueCopy.h)가 정적 표를 준다. 대입 묶음이 값 부분 트리의 사본을
// 만들고(copy) 게시 때 옮기는(swap) 데 쓴다.
//
// 사용 예:
//   const RuntimeValueOps& ops = detail::ValueOpsOf<Array<String>>();
//   alignas(Array<String>) unsigned char storage[sizeof(Array<String>)];
//   ops.construct(storage, allocator);
//   auto copied = ops.copy(storage, &source, allocator);   // 실패하면 storage는 빈 배열 그대로
//   ops.destroy(storage);
struct RuntimeValueOps {
    usize size = 0;
    usize alignment = 0;
    // NativeTypeKey<T>()다(분리된 값과 경로 thunk의 멤버 형식을 대조한다).
    const void* nativeType = nullptr;
    // storage(size·alignment를 지키는 빈 저장소)에 기본 값을 만든다(noexcept T(Allocator&)가 있으면
    // allocator를 넘기고 없으면 T() — 정적 배열은 원소마다). 부르는 쪽은 detail::ConstructValue를
    // 쓴다(constructWith가 있는 값 — RuntimeStructOps와 같은 규칙).
    void (*construct)(void* storage, Allocator& allocator) noexcept = nullptr;
    // 값을 소멸한다(저장소는 반환하지 않는다).
    void (*destroy)(void* value) noexcept = nullptr;
    // 깊은 복사(RuntimeStructOps::copy와 같은 계약 — 실패하면 destination 그대로). 복사할 수 없는
    // 타입은 null이다.
    Result<void> (*copy)(void* destination, const void* source,
                         Allocator& allocator) noexcept = nullptr;
    // 무할당 교환이다. 교환할 수 없는 타입은 null이다.
    void (*swap)(void* first, void* second) noexcept = nullptr;
    // 값 트리 안의 hook 있는 struct를 안쪽부터 검증한다(RuntimeStructOps::validateTree와 같은 계약
    // — Docs/Design/CurveData/README.ko.md 9.1절). 트리에 hook이 없는 타입은 null이다.
    Result<void> (*validateTree)(const void* value) noexcept = nullptr;
    // 문맥이 필요한 생성이다(RuntimeStructOps::constructWith와 같은 규칙 — 런타임 struct의 값
    // 연산 사본이 옮긴다). 위치 초기화(값 표 상수)와 맞게 끝에 둔다.
    Result<void> (*constructWith)(void* storage, Allocator& allocator,
                                  const void* context) noexcept = nullptr;
    const void* constructContext = nullptr;
    // Optional<T> 값의 내부다(Docs/Design/ScriptRuntime/27-EI5i.ko.md 31.1절 i-D5 — 형식을 모르는
    // 호출자가 함수 반환 Optional<struct>를 읽는다). optionalElement는 T의 값 연산 표이고,
    // optionalValue는 값이 있으면 내부 T의 주소, 없으면 null이다. Optional이 아닌 타입은 둘 다
    // null이다.
    const RuntimeValueOps* optionalElement = nullptr;
    const void* (*optionalValue)(const void* optional) noexcept = nullptr;
    // C++ 형식의 이름이다(detail::NativeTypeName<T>() — Object/NativeTypeName.h, 정적 수명).
    // nativeType이 모듈마다 다른 형식을 다른 모듈이 만든 표와 견줄 때 쓴다(Docs/Design/
    // ChangeNotification.ko.md CN-D32). Monolithic 타깃과 실행 중에 만든 표는 비어 있다.
    StringView typeName{};
};

// 함수 칸 Array<E>의 형식 무관 보기다(Docs/Design/ScriptRuntime/27-EI5i.ko.md 31.4절 i3-D1·
// 31.6절 — C++ 형식을 모르는 호출자가 반환 배열을 읽고 인자 배열을 채운다). element는 E의 값 연산
// 표, size는 원소 수, at은 index(< size) 원소의 주소(읽기만 한다), readElement는 단일 값
// 원소(수·enum·문자열·참조 등 — FieldValue로 읽는 형식)를 value에 읽는다(struct·수학 값 등
// aggregate 원소는 null — 호출자가 원소 주소로 읽는다). 정적 수명이다.
//
// 쓰기 연산은 인자 칸에만 쓴다. reset은 배열을 비우고 기본값 원소 count개로 채운다(실패하면 만든
// 원소까지만 남는다 — OutOfMemory·Overflow). elementAt은 index(< size) 원소의 쓸 수 있는 주소로,
// 다음 reset까지 유효하다. writeElement는 단일 값 원소에 value를 쓴다(RuntimeParameterOps::write와
// 같은 변환·검사 — aggregate 원소는 null이고 호출자가 elementAt 주소에 쓴다).
//
// 사용 예:
//   const RuntimeArrayView* view = nullptr;
//   const void* array = nullptr;
//   if (call.ArrayResult(view, array)) {
//       for (usize index = 0; index < view->size(array); ++index) {
//           const void* element = view->at(array, index);
//       }
//   }
//   void* argument = nullptr;
//   if (call.ArrayArgument(0, view, argument) && view->reset(argument, 2)) {
//       view->writeElement(registry, access, view->elementAt(argument, 0), first, allocator);
//   }
struct RuntimeArrayView {
    const RuntimeValueOps* element = nullptr;
    usize (*size)(const void* array) noexcept = nullptr;
    const void* (*at)(const void* array, usize index) noexcept = nullptr;
    Result<void> (*readElement)(const void* element, FieldValue& value) noexcept = nullptr;
    Result<void> (*reset)(void* array, usize count) noexcept = nullptr;
    void* (*elementAt)(void* array, usize index) noexcept = nullptr;
    Result<void> (*writeElement)(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 void* element, const FieldValue& value,
                                 Allocator& valueAllocator) noexcept = nullptr;
};

// 함수 매개변수·반환 칸 하나의 연산이다(Docs/Design/FunctionReflection.ko.md FD9). value는 칸
// C++ 형식의 값 ops(생성·소멸·복사 — detail::ValueOpsOf<T>())다. write는 FieldValue를 칸에
// 쓰고(필드 쓰기와 같은 변환·검사 — weak 대상 생존·기대 타입, Name 토큰 pool, ClassRef 등록, 정수
// 폭), read는 칸을 FieldValue로 읽는다. struct·컨테이너 칸(FieldValue로 통째 읽고 쓰지 않는 형식)은
// 둘 다 null이고 같은 C++ 형식의 값을 value.copy로 넣고 꺼낸다(FunctionCall::SetArgumentValue).
struct RuntimeParameterOps {
    const RuntimeValueOps* value = nullptr;
    Result<void> (*write)(ObjectRegistry& registry, const ObjectAccessContext& access, void* slot,
                          const FieldValue& value, Allocator& valueAllocator) noexcept = nullptr;
    Result<void> (*read)(const void* slot, FieldValue& value) noexcept = nullptr;
    // staged 객체에 쓸 값의 변환이다(객체 밖 필드의 staged 쓰기 — Docs/Design/
    // ExternalFieldStorage.ko.md XF3a). weak 참조 칸만 둔다(그 트랜잭션의 공개 전 대상도 받는다 —
    // ValidateStagedWeakTarget). 비어 있으면 write를 그 트랜잭션 Registry로 부른다.
    Result<void> (*writeStaged)(ConstructionContext& construction, void* slot,
                                const FieldValue& value,
                                Allocator& valueAllocator) noexcept = nullptr;
    // 칸이 Array<E>(Registry 배열 아님)일 때의 보기다(31.4절 i3-D1). 그 밖은 null이다.
    const RuntimeArrayView* array = nullptr;
    // 칸이 컨테이너일 때 원소를 읽고 바꾸는 연산이다(RuntimeFieldOps::container와 같다 — RPC의
    // 인자를 싣는다, Docs/Design/GameNetworking 8.13절). 컨테이너가 아니면 null이다.
    const RuntimeContainerOps* container = nullptr;
};

namespace detail {
// 상자 진입 함수다(정의와 계약은 Object/DetachedPath.h — 같은 별칭의 재선언).
using DetachedPathFunction = Result<void> (*)(PathCursor& cursor, void* value) noexcept;
} // namespace detail

// 객체 밖 필드 연산의 대상이다(Docs/Design/ExternalFieldStorage.ko.md XF-D3). 세 모드 중 하나다:
// 게시(registry·access·handle — 게시된 객체), staged(construction·handle — 공개 전 객체의 로드·
// override·spawn 값), raw(handle null — 클래스 기본값 레코드, host는 클래스 초기값을 준다).
struct ExternalFieldTarget {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    ConstructionContext* construction = nullptr;
    ObjectHandle handle{};
};

// 준비한 객체 밖 쓰기다(XF-D13 — prepareStore가 채우고 commitStore·discardStore가 해석한다). 엔진이
// 소유하는 고정 저장소이며 내용은 host만 안다. 상한을 넘는 준비는 host가 자기 할당을 가리킨다.
inline constexpr usize PreparedExternalStoreBytes = 64;

struct PreparedExternalStore {
    alignas(16) uint8 bytes[PreparedExternalStoreBytes] = {};
};

// 객체 밖 필드(VM instance 저장소 등)의 host 연산이다(Docs/Design/ExternalFieldStorage.ko.md XF-D2·
// XF-D3·XF-D13). 엔진은 값의 주소를 보지 않고 필드 형식의 엔진 값(상자)으로만 주고받는다. 상자는
// slot->value로 만들고 소멸한다. 콜백은 noexcept이고 Registry 잠금 밖에서 불린다 — load·
// prepareStore는 읽기 Borrow(또는 staged 접근)·encode 고정 아래, commitStore는 쓰기 Borrow 또는
// 묶음 게시 안이다. 그 객체의 Registry 쓰기 재진입은 Busy다.
//
// slot: 상자 형식 연산(값 ops + FieldValue 변환 — 함수 칸과 같다, FunctionReflection FD9). 단일 값
//   필드는 read·write가 있고 aggregate(struct·배열·Map·Set·Optional<값 struct>)는 둘 다 null이다.
// enter: 상자 아래 경로(struct 멤버·원소)로 들어가는 함수다. aggregate 필드에 필수.
// encodeValue·decodeValue: 상자 값의 wire codec이다(encode는 wire tag를 돌려준다). decode는
//   construction·box가 null이면 1단계(검증만 — 값을 만들지 않는다), 아니면 2단계(그 트랜잭션의
//   owner 객체용 값을 box에 만든다 — Name 토큰·weak 대상은 트랜잭션 기준)다. 엔진 형식 T의 표준
//   구현은 Object/ExternalFieldOps.h의 detail::MakeExternalFieldOps<T, Target>다.
// load: target의 값을 box(slot->value로 만든 기본 값)에 넣는다. 실패하면 box는 정해지지 않는다.
// prepareStore: box 값을 host 표현으로 바꿀 준비를 prepared에 한다(할당·검사 — 실패할 수 있다).
//   상자는 dispatcher가 소멸하므로 host는 상자 안 버퍼를 보관하지 않고 복사한다. 실패한 준비는
//   prepared에 거둘 것을 남기지 않는다(discardStore를 부르지 않는다).
// commitStore: 준비한 값을 넣는다(교환 — 옛 host 값은 prepared로 옮긴다, 실패·할당·해제가 없다
//   — 묶음 게시 구간 안에서 불린다). discardStore: prepared에 남은 것(넣지 않은 준비, 또는 확정 뒤
//   옛 값)을 거둔다. 성공한 prepareStore 하나에는 discardStore가 정확히 한 번(확정했으면 확정 뒤 —
//   구간 밖) 불린다. 객체 안 자리가 옛 값을 상자에 남겨 구간 밖에서 반환하는 것과 같은 모양이다.
struct RuntimeExternalFieldOps {
    const void* context = nullptr;
    const RuntimeParameterOps* slot = nullptr;
    detail::DetachedPathFunction enter = nullptr;
    Result<uint32> (*encodeValue)(const RuntimeExternalFieldOps& self, const void* box,
                                  ArchiveWriter& payload,
                                  FieldEncodeContext& context) noexcept = nullptr;
    Result<void> (*decodeValue)(const RuntimeExternalFieldOps& self,
                                ConstructionContext* construction, ObjectHandle owner, void* box,
                                const FieldView& field,
                                FieldDecodeContext& context) noexcept = nullptr;
    Result<void> (*load)(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                         void* box) noexcept = nullptr;
    Result<void> (*prepareStore)(const RuntimeExternalFieldOps& self,
                                 const ExternalFieldTarget& target, void* box,
                                 PreparedExternalStore& prepared) noexcept = nullptr;
    void (*commitStore)(const RuntimeExternalFieldOps& self,
                        PreparedExternalStore& prepared) noexcept = nullptr;
    void (*discardStore)(const RuntimeExternalFieldOps& self,
                         PreparedExternalStore& prepared) noexcept = nullptr;
    // 형식 지움 Optional<struct> 상자의 내부 struct 값
    // 연산이다(Docs/Design/ExternalFieldStorage.ko.md XF-D17 — decode 2단계가 빈 상자에 채운다). 그
    // 밖의 함수표에서는 null이다.
    const RuntimeValueOps* inner = nullptr;
    // 상자가 C++ 형식 T일 때 그 값의 값 자리
    // 표다(value·element·elementValue·instancedContent·resize — address는 비어 있다).
    // MakeExternalFieldOps<T, Target>가 채운다. 형식 지움 상자는 null이고 값 자리 풀기가 enter로
    // 상자 종류를 가린다(Docs/Design/StateTree 13.2절). 둘 다 아니면 그 필드의 값 자리는
    // Unsupported다.
    const RuntimeStructFieldOps* member = nullptr;
};

namespace detail {

// 문맥 없는 construct 자리를 채우는 Fatal 함수다(constructWith가 있는 런타임 struct — XF-D22).
// Core가 detail::ConstructValue를 거치지 않고 construct를 직접 부르면 여기서 멈춘다.
[[noreturn]] ROCKS_OBJECTRUNTIME_API void ConstructWithoutContext(void* storage,
                                                                  Allocator& allocator) noexcept;

// struct·값 하나를 storage에 기본 값으로 만든다(XF-D22): constructWith가 있으면 constructContext와
// 함께(할당 실패는 OutOfMemory — storage는 빈 저장소로 남는다), 없으면 construct다(늘 성공). Core
// 안의 struct·값 생성은 모두 이 함수를 쓴다(직접 construct 호출 금지 — policy
// struct-construct-calls).
template <class Ops>
[[nodiscard]] Result<void> ConstructValue(const Ops& ops, void* storage,
                                          Allocator& allocator) noexcept {
    if (ops.constructWith != nullptr) {
        return ops.constructWith(storage, allocator, ops.constructContext);
    }

    ops.construct(storage, allocator);
    return Result<void>::Success();
}

// 형식 지움 객체 밖 상자의 native 키다(Docs/Design/ExternalFieldStorage.ko.md XF-D15 — 상자와
// 함수표는 Object/ExternalFieldOps.h MakeErasedExternalFieldOps). 함수표 valueNativeType에 두면
// 등록이 enum 대상의 native 형식 대조를 건너뛴다(그 필드는 단일 값 객체 밖 필드이고 상자가 형식
// 지움 상자여야 한다 — 아니면 InvalidArgument).
ROCKS_OBJECTRUNTIME_API const void* ErasedValueNativeType() noexcept;
// 형식 지움 Optional<struct> 상자(detail::ErasedOptionalStruct — XF-D17)의 native 키다.
ROCKS_OBJECTRUNTIME_API const void* ErasedOptionalStructNativeType() noexcept;
} // namespace detail

// 외부 instance의 엔진 수명 hook 종류다(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1a —
// 엔진 수명 dispatch가 C++ 가상 함수와 함께 부른다). 비트 합(1 << 값)이 선언한 hook이다.
// Construct는 게임 hook을 돌리지 않는 엔진 계층(World 편집 모드)이 값을 decode하지 않은 새 객체에
// 등록 뒤 한 번 부르는 생성 초기화다(UE 생성자·construction script 대응 — ScriptRuntime 35장
// 32.110절 f3c-D2). 게임 hook을 돌리는 계층은 Actor·Component·WorldService에 부르지 않는다(Awake
// fresh가 생성 초기화를 겸한다). 예외는 스크립트 객체 host다(46장 33.12절 so-D4): prepare가 쓴
// 값을 `$init`이 덮지 않게 prepare 앞에서 fresh로 부르고 Awake는 fresh 없이 부른다.
enum class ExternalLifecycleHook : uint8 {
    Awake,
    Enable,
    Start,
    Tick,
    FixedTick,
    LateTick,
    Disable,
    Destroy,
    Construct,
    Count
};

inline constexpr uint32 ExternalLifecycleHookBit(ExternalLifecycleHook hook) noexcept {
    return uint32{1} << static_cast<uint32>(hook);
}

// 모든 hook 비트다(등록 검사 — 범위 밖 비트는 InvalidArgument).
inline constexpr uint32 ExternalLifecycleAllHooks =
    (uint32{1} << static_cast<uint32>(ExternalLifecycleHook::Count)) - 1;

// 클래스 Tick 기본값의 단계다(ScriptRuntime 11장 14절 EI3b1d — 엔진 OnTick 단계 중 스크립트가 고를
// 수 있는 것. World가 자기 TickPhase로 switch해 옮긴다, 값 동기에 기대지 않는다).
enum class ExternalTickPhase : uint8 {
    PrePhysics,
    PostPhysics,
    PreRender,
    Count
};

// ExternalTickDefaults::set 비트다(쓴 값).
inline constexpr uint8 ExternalTickPhaseSet = 1u << 0;
inline constexpr uint8 ExternalTickIntervalSet = 1u << 1;
inline constexpr uint8 ExternalTickPrioritySet = 1u << 2;
inline constexpr uint8 ExternalTickAllSet =
    ExternalTickPhaseSet | ExternalTickIntervalSet | ExternalTickPrioritySet;

// 외부 클래스의 Tick 설정 기본값이다(EI3b1d — Sparks `@tick`, UE BP 클래스 기본값의
// PrimaryActorTick 대응). World가 생성 경로(Spawn·AddComponent)에서 객체를 공개한 직후 set 비트의
// 값을 객체 Tick 설정에 쓴다(C++ 생성자 값을 덮고, 지연 Spawn 중 호출자·OnAwake·실행 중 변경과 저장
// 값이 이긴다). set이 0이면 쓰지 않는다. 등록 검사(InvalidArgument): 정의 밖 비트, Phase 비트인데
// Tick hook 비트가 없음, 비트가 있는데 Tick 계열 hook 비트가 없음, 범위 밖 phase, 유한한 0 이상이
// 아닌 interval, 비트 없는 값 칸이 0이 아님.
struct ExternalTickDefaults {
    uint8 set = 0;
    ExternalTickPhase phase = ExternalTickPhase::PrePhysics;
    double intervalSeconds = 0.0;
    int32 priority = 0;
};

// Destroy hook이 받는 정리 이유다(엔진 계층의 정리 이유를 그 계층이 옮긴다 — World
// EndPlayReason은 switch로 옮긴다, 값 동기에 기대지 않는다).
enum class ExternalEndReason : uint8 {
    Destroyed,
    LevelTransition,
    RemovedFromWorld,
    Quit,
    TryoutEnded
};

// 수명 통로 한 번의 인자다.
struct ExternalLifecycleCall {
    ExternalLifecycleHook hook = ExternalLifecycleHook::Awake;
    // Tick 계열의 경과 시간(초)이다.
    double deltaSeconds = 0.0;
    // Destroy의 정리 이유다.
    ExternalEndReason endReason = ExternalEndReason::Destroyed;
    // Awake·Construct: 값을 decode하지 않은 새 객체다(통로가 새 객체 초기화를 부를지 정한다 —
    // 로드·편입·복원은 거짓, Construct는 늘 참).
    bool fresh = false;
    // Awake·Enable·Construct: 그 객체를 처음 활성화하는 생성·편입 묶음 안이다(재활성화면 거짓).
    // 이때의 Faulted는 그 생성의 실패다.
    bool spawning = false;
    // 이 진입의 엔진 프레임이 pause인지다(디버그 단일 스텝 프레임은 pause가 아니다). 통로가 pause
    // 중 실행하지 않을 hook(스크립트 Start 등)을 판단한다.
    bool paused = false;
    // 엔진 계층의 단계 번호다(World는 TickPhase 값 — Core는 해석하지 않는다). frameIndex와 함께
    // 통로가 같은 단계의 진입을 묶는다.
    uint8 phase = 0;
    // 엔진 프레임 번호다.
    uint64 frameIndex = 0;
};

// 수명 통로의 결과다.
enum class ExternalLifecycleOutcome : uint8 {
    Done,
    // Start만: hook이 정지했다(완료는 통로 쪽이 엔진 계층에 따로 알린다 — World
    // CompleteExternalStart).
    Pending,
    // Awake·Construct와 spawning Enable만: hook fault·실패로 그 생성이 실패한다(SL 5.1절 SD43). 그
    // 밖의 hook fault는 통로가 처리하고 Done을 돌려준다.
    Faulted
};

// 스크립트 재정의 호출(RuntimeExternalInstanceOps::invoke)의 결과다(Docs/Design/ScriptRuntime/
// 40-EI10-Plan.ko.md 33.3절 e10-D9). called면 host가 frame에 결과(결과 칸, ReturnsResult면 실패
// 코드)를 썼다. 아니면 스크립트를 돌리지 않았거나 결과를 쓰지 못했고, reason이 그 원인이다(33.4절
// 표 — WrongThread·WrongContext·NotReady·Busy·CapacityExceeded·DependencyFailed·변환 오류).
struct ExternalInvokeOutcome {
    bool called = false;
    ErrorCode reason = ErrorCode::None;
};

// 버튼 함수 호출의 결과다(Object/EditorButtons.h의 CallEditorButton). finished면 함수가 끝까지
// 돌았고 error는 그 함수가 돌려준 실패다(`Result<void>` — 성공은 None). 아니면 부르지 못했거나
// fault로 멈췄고 error가 원인이다(fault는 DependencyFailed).
struct EditorButtonOutcome {
    bool finished = false;
    ErrorCode error = ErrorCode::None;

    bool Succeeded() const noexcept {
        return finished && error == ErrorCode::None;
    }
};

// host instance(객체 밖 필드 저장소·VM instance) 수명
// hook이다(Docs/Design/ExternalFieldStorage.ko.md XF-D6). attach는 native 생성자 직후(선언
// subobject·기본값·decode보다 먼저) host 저장소를 만들고 초기값을 채운다 — 실패하면 그 생성이
// 실패한다. release는 attach가 성공한 객체의 소멸 직전에 정확히 1회 불린다(회수 관찰자 뒤). 둘 다
// Registry 처리 표시 아래·잠금 밖에서 소유 스레드로 불린다 — 할 수 있는 것은 넘겨받은 객체의 C++
// 멤버 읽기와 host 자료 할당·초기화·반환이고, Registry 호출(생성·쓰기·경로 읽기)은 Busy다(그런
// 초기화는 host의 시작 단계로 미룬다). context(host 문맥)는 그 Registry보다 오래 산다(종료·소멸의
// 회수가 release를 부른다).
//
// 수명 통로(EI3b1a): lifecycleHooks는 선언한 hook의 비트 합(기반 사슬 누적 — 가장 파생된 레코드의
// 것을 쓴다)이고 lifecycle은 그 hook을 부르는 함수다. 엔진 수명 dispatch(World)가 소유 스레드에서
// Borrow 밖, attach가 성공한 객체에만 부른다 — 준비 hook은 C++ 가상 함수 뒤, 정리 hook은 앞이다.
// 통로 안에서 Registry·엔진 API를 부를 수 있다(엔진 hook과 같은 규칙). 결과 오류는 기반 오류(할당
// 등)다. 비트가 있으면 lifecycle과 attach·release가 함께여야 하고, 범위 밖 비트·비트 없는
// lifecycle은 등록이 InvalidArgument로 거부한다.
//
// 스크립트 재정의(Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md e10-D9): overrides는 이 타입이 그
// 함수 ID(재정의한 엔진 함수, IR-D14·interface 구현은 interface 함수 ID)를 스크립트로 구현했는지다
// (할당 없음). invoke는 그 구현을 frame(그 함수의 FD7 호출 frame)의 인자로 부르고 결과를 frame에
// 쓴다. 둘 다 소유 스레드에서 생성 대리·interface thunk가 부른다. 둘은 함께 두고, 두면 attach도
// 있어야 한다(등록 InvalidArgument).
//
// pressButton은 이 타입의 버튼 함수(TypeEditorMeta::buttons — 기반 스크립트 타입의 것과, C++
// 기반이 선언하고 스크립트가 재정의한 것(overrides가 참) 포함)를 부른다(55-EI13.ko.md 55.4절).
// 부르는 쪽은 CallEditorButton뿐이다. 없으면 null이고, 두면 attach도 있어야 한다.
struct RuntimeExternalInstanceOps {
    const void* context = nullptr;
    Result<void> (*attach)(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                           Object& object) noexcept = nullptr;
    void (*release)(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept = nullptr;
    uint32 lifecycleHooks = 0;
    Result<ExternalLifecycleOutcome> (*lifecycle)(
        const RuntimeExternalInstanceOps& self, ObjectHandle handle,
        const ExternalLifecycleCall& call) noexcept = nullptr;
    // 클래스 Tick 기본값이다(EI3b1d — 사슬을 모은 이 클래스의 값).
    ExternalTickDefaults tickDefaults{};
    bool (*overrides)(const RuntimeExternalInstanceOps& self,
                      const Guid& functionId) noexcept = nullptr;
    ExternalInvokeOutcome (*invoke)(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                                    const Guid& functionId, void* frame) noexcept = nullptr;
    EditorButtonOutcome (*pressButton)(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                                       const Guid& functionId) noexcept = nullptr;
};

// 리플렉션 함수 하나의 생성 연산이다(UE 생성 exec thunk·Parms 대응 — Docs/Design/
// FunctionReflection.ko.md FD7). construct는 호출 frame(FunctionSchema::frameSize·frameAlignment의
// 빈 저장소)에 모든 칸을 기본값으로 만들고(할당 실패면 만든 칸을 되돌린다), destroy는 소멸한다.
// invoke는 대상 handle을 해석해(Const면 읽기 — Resolve, 그 밖은 쓰기 — ResolveForWrite, static은
// VerifyAccess만) frame의 인자로 함수를 부르고 반환값·함수의 실패 코드를 frame에 쓴다. 대상 해석
// 실패(WrongThread·WrongContext·StaleHandle·Destroyed·TypeMismatch·Busy·ShuttingDown)만 그
// 오류이고, 함수 자신의 실패(ReturnsResult)는 성공으로 돌아와 errorOffset의 ErrorCode에 남는다.
// parameters는 schema 매개변수 순서다. 스크립트 재정의의 기반 구현 호출은 함수가 아니라 대상 타입의
// 대리 연산(RuntimeScriptProxyOps::baseCalls)이 맡는다(40-EI10-Plan.ko.md e10-D4).
// invokeUnpublished는 같은 호출을 공개 전 객체의 주소로 바로 한다(FunctionCall::InvokeUnpublished —
// 선언 subobject의 생성 인자). ScriptSetter 함수에만 있고 그 밖은 null이다.
// validate는 받은 RPC를 돌리기 전에 묻는 함수다(FunctionCall::Validate — Docs/Design/GameNetworking
// 8.10절). 대상을 읽기로 열고 frame의 인자로 검증 함수를 부른다. Server RPC에만 있을 수 있다.
struct RuntimeFunctionOps {
    Guid functionId{};
    Result<void> (*construct)(void* frame, Allocator& allocator) noexcept = nullptr;
    void (*destroy)(void* frame) noexcept = nullptr;
    Result<void> (*invoke)(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle self, void* frame) noexcept = nullptr;
    Span<const RuntimeParameterOps> parameters{};
    RuntimeParameterOps result{};
    // frame 안 함수 실패 코드(ErrorCode)의 위치다(ReturnsResult 함수만 — 그 밖은 0이고 읽지
    // 않는다).
    uint32 errorOffset = 0;
    Result<void> (*invokeUnpublished)(Object& self, void* frame) noexcept = nullptr;
    Result<bool> (*validate)(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle self, const void* frame) noexcept = nullptr;
};

// 리플렉션 interface 등록의 실행 정보다(TypeRegistry::RegisterInterface — Docs/Design/
// InterfaceReflection.ko.md IR-D3). nativeType은 interface C++ 타입의 키(NativeTypeKey<I>()),
// nativeBaseType은 base interface의 키(base가 없으면 null)다. interface는 객체를 만들지 않으므로
// 생성·소멸·trace가 없다. functions는 interface 자기 리플렉션 함수의 연산이다(TypeSchema::
// functions와 같은 수·순서 — IF1c, 등록이 깊게 복사한다): invoke thunk가 대상 객체의 구현 표에서
// interface 포인터를 찾아 가상 호출한다(미구현 TypeMismatch). 동적 모듈이면 module로 코드 수명을
// 유지한다.
struct RuntimeInterfaceOps {
    const void* nativeType = nullptr;
    const void* nativeBaseType = nullptr;
    ModuleLease module;
    Span<const RuntimeFunctionOps> functions{};
};

// 이벤트 바인딩 나열의 방문 함수다(RuntimeEventOps::bindings — 바인딩 하나마다 대상·FunctionId,
// resolved는 살아 있는 바인딩이면 참·미해결 레코드면 거짓 — ED24).
// 실패를 돌려주면 나열이 그 오류로 멈춘다.
using EventBindingVisitor = Result<void> (*)(void* user, ObjectHandle target, Guid functionId,
                                             bool resolved) noexcept;

// C++ 형식을 모르는 이벤트 구독자의 연산이다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md d1-D1 —
// Sparks host). 모두 할당하지 않고 사용자 코드를 부르지 않는다(alive·release는 Event 정리·소멸
// 경로에서 재진입해 불린다 — 같은 Event를 바꾸지 않는다).
// - alive: 이 구독이 아직 유효한지다(Core C1 생존 판정 — 거짓이면 불리지 않고 다음 정리에서
//   해제된다).
// - deliver: 발행 하나다. frame은 발행 frame(RuntimeEventOps::frameLayout 배치 — 인자를 한 번
// 복사한
//   값, 이 호출 동안만 유효)이고, 복사에 실패했으면 nullptr와 그 오류다. 발행 안에서 불린다.
// - release: 항목이 없어졌다(subscribe에 넘긴 구독자마다 정확히 한 번 —
// RuntimeEventOps::subscribe).
struct EventSubscriberOps {
    bool (*alive)(const void* state, uint64 key) noexcept = nullptr;
    void (*deliver)(void* state, uint64 key, const void* frame, ErrorCode error) noexcept = nullptr;
    void (*release)(void* state, uint64 key) noexcept = nullptr;
};

// 형식 지움 구독자 하나다(ops·state·key — key는 구독자가 정하는 칸·세대 값). state와 ops 코드는
// 그 구독자의 항목이 남아 있는 동안(마지막 release까지 — 발행자 지연 회수 포함) 살아 있어야 한다.
struct EventSubscriber {
    const EventSubscriberOps* ops = nullptr;
    void* state = nullptr;
    uint64 key = 0;
};

// 리플렉션 이벤트 필드 하나의 연산이다(Docs/Design/EventReflection.ko.md ED16 — 필드 형식
// Event<Args...>, 또는 host가 형식 없이 담는 이벤트 — FrameEvent, ScriptRuntime 13장 d2-D2). 모든
// thunk는 첫 인자로 자기 연산표(self — context를 읽는다)를 받는다: `ops.bind(ops, registry, ...)`.
// 모든 thunk는 publisher(이벤트 필드를 가진 객체 — Alive여야 한다)를 해석하고 그 Registry
// 오류(WrongThread·WrongContext·StaleHandle·Destroyed·TypeMismatch·Busy· ShuttingDown)를 그대로
// 돌려준다: 바꾸는 연산은 쓰기 Borrow(ResolveForWrite — encode 고정 중이면 Busy), 발행은 읽기
// Borrow다. 생성 코드와 손으로 만든 함수표 모두
// detail::MakeEventOps<&Class::member>(fieldId)(Object/EventOps.h)로 만든다 — thunk는 발행자
// 클래스 모듈 image에 있고 RuntimeTypeOps::module이 코드 수명을 지킨다. 파괴 요청 뒤에는 연산표로
// 지우지 않는다: 논리 파괴의 정리가 RequestDestroy 전에 비우고(ED8), 그 뒤에는 발행할 수 없으며
// 회수 때 Event 소멸자가 남은 항목을 정리한다.
//
// - bind: target의 리플렉션 함수 functionId를 바인딩한다(Event::TryBind — AlreadyExists·NotFound·
//   TypeMismatch·InvalidArgument·할당 실패).
// - unbind: 리플렉션 바인딩 handle 하나를 지운다(Event::Unbind — native 구독 handle·없는 handle은
//   NotFound).
// - unbindFunction: target의 functionId 바인딩과 같은 쌍의 미해결 레코드를 지운다
//   (Event::Unbind(target, functionId) — handle은 저장해도 유지되지 않으므로 도구·저장 경로는 이
//   쌍으로 지운다, 둘 다 없으면 NotFound).
// - unbindAll: target을 대상으로 하는 리플렉션 바인딩과 미해결 레코드를 모두 지우고 그 수를
// 돌려준다
//   (Event::UnbindAll(target)).
// - clear: native 구독·미해결 레코드까지 모두 지운다(Event::Clear — 발행자 논리 파괴).
// - compact: 죽은 대상의 바인딩·미해결 레코드를 지우고 그 수를 돌려준다(Event::Compact).
// - subscribe: 형식 지움 구독자를 native 구독으로 더한다(ScriptRuntime 13장 d1-D1 — 저장하지
//   않는다). 항목은 발행마다 인자를 발행 frame에 한 번 복사해 deliver를 부른다. release 계약:
//   넘긴 구독자마다 정확히 한 번 — 성공이면 항목이 없어질 때(Remove·정리·Clear·발행자 회수), 실패면
//   돌아오기 전이다. 실패: ops나 그 함수가 null이면 InvalidArgument(이때만 release가 없다), 발행자
//   해석 오류(Registry 그대로), alive가 이미 거짓이면 InvalidArgument, 할당 실패. 구독자 계약:
//   subscribe 호출 동안 alive는 참이어야 한다(TryAdd가 넣기 전에 생존을 본다).
// - unsubscribe: subscribe가 준 handle의 항목을 지운다(Event::Remove — 없으면 NotFound).
// - keepUnresolved: 풀리지 않은 바인딩을 미해결 레코드로 보존한다(Event::TryKeepUnresolved — ED24,
//   에디터 로드의 바인딩 단계. null 대상·0 FunctionId는 InvalidArgument, 같은 쌍은 AlreadyExists).
// - bindings: 살아 있는 리플렉션 바인딩(resolved 참)과 미해결 레코드(resolved 거짓 — ED24)를 등록
//   번호 순서로 visitor(user, target, functionId, resolved)에 넘긴다
//   (Event::ForEachBinding — 읽기 Borrow라 저장의 encode 고정 중에도 된다, ED20). native 구독은
//   나열하지 않는다. visitor의 실패는 그대로 돌려준다. visitor 안에서 이 이벤트를 바꾸지 않는다.
// - broadcastFromFrame: construct로 만든 발행 frame의 인자로 발행한다(Event::TryBroadcast). 발행
//   동안 발행자 Borrow를 쥔다(리플렉션 함수 thunk와 같다 — 구독자가 부른 Collect는 Busy다). frame은
//   바꾸지 않고, 배치는 검사하지 않는다(호출자가 construct로 만든 frame — 안전 래퍼는 EV4 host).
// - construct·destroy: 발행 frame(frameSize·frameAlignment의 빈 저장소)의 칸을 기본값으로 만들고
//   소멸한다. 칸 배치는 FieldSchema::eventParameters의 offset이고 BindingFrame<Args...>와 같다
//   (ED17). parameters는 칸마다 값 연산이다(FunctionCall 쓰기·읽기와 같은 RuntimeParameterOps).
// - frameLayout: 발행 frame의 기대 배치(FunctionSignatureMatches에 넘겨 바인딩 후보 함수를 거른다 —
//   에디터 목록). 생성 코드는 정적 저장소, host는 클래스 레코드다(context와 같은 수명 — 등록은
//   포인터를 그대로 복사하고 digest·error 칸을 확인한다).
struct RuntimeEventOps {
    Guid fieldId{};
    // thunk 문맥이다(ScriptRuntime 13장 d2-D2 — 객체 밖 필드 XF-D4와 같은 방법). 생성 thunk는 쓰지
    // 않는다(null). host 연산표는 이벤트마다 자기 항목을 가리킨다. 가리키는 저장소(와 host
    // frameLayout)는 그 타입 레코드가 retire될 때까지 살아야 한다 — 교체(RegisterRevision) 뒤에도
    // 옛 레코드의 lease가 남아 있으면 옛 연산표가 불린다(ExternalFieldStorage 6절 교체 뒤 문맥과
    // 같다).
    const void* context = nullptr;
    Result<DelegateHandle> (*bind)(const RuntimeEventOps& self, ObjectRegistry& registry,
                                   const ObjectAccessContext& access, ObjectHandle publisher,
                                   ObjectHandle target, Guid functionId) noexcept = nullptr;
    Result<void> (*unbind)(const RuntimeEventOps& self, ObjectRegistry& registry,
                           const ObjectAccessContext& access, ObjectHandle publisher,
                           DelegateHandle handle) noexcept = nullptr;
    Result<void> (*unbindFunction)(const RuntimeEventOps& self, ObjectRegistry& registry,
                                   const ObjectAccessContext& access, ObjectHandle publisher,
                                   ObjectHandle target, Guid functionId) noexcept = nullptr;
    Result<usize> (*unbindAll)(const RuntimeEventOps& self, ObjectRegistry& registry,
                               const ObjectAccessContext& access, ObjectHandle publisher,
                               ObjectHandle target) noexcept = nullptr;
    Result<void> (*clear)(const RuntimeEventOps& self, ObjectRegistry& registry,
                          const ObjectAccessContext& access,
                          ObjectHandle publisher) noexcept = nullptr;
    Result<usize> (*compact)(const RuntimeEventOps& self, ObjectRegistry& registry,
                             const ObjectAccessContext& access,
                             ObjectHandle publisher) noexcept = nullptr;
    Result<DelegateHandle> (*subscribe)(const RuntimeEventOps& self, ObjectRegistry& registry,
                                        const ObjectAccessContext& access, ObjectHandle publisher,
                                        EventSubscriber subscriber) noexcept = nullptr;
    Result<void> (*unsubscribe)(const RuntimeEventOps& self, ObjectRegistry& registry,
                                const ObjectAccessContext& access, ObjectHandle publisher,
                                DelegateHandle handle) noexcept = nullptr;
    Result<void> (*bindings)(const RuntimeEventOps& self, ObjectRegistry& registry,
                             const ObjectAccessContext& access, ObjectHandle publisher,
                             EventBindingVisitor visitor, void* user) noexcept = nullptr;
    Result<void> (*keepUnresolved)(const RuntimeEventOps& self, ObjectRegistry& registry,
                                   const ObjectAccessContext& access, ObjectHandle publisher,
                                   ObjectHandle target, Guid functionId) noexcept = nullptr;
    Result<void> (*broadcastFromFrame)(const RuntimeEventOps& self, ObjectRegistry& registry,
                                       const ObjectAccessContext& access, ObjectHandle publisher,
                                       void* frame) noexcept = nullptr;
    Result<void> (*construct)(const RuntimeEventOps& self, void* frame,
                              Allocator& allocator) noexcept = nullptr;
    void (*destroy)(const RuntimeEventOps& self, void* frame) noexcept = nullptr;
    Span<const RuntimeParameterOps> parameters{};
    uint32 frameSize = 0;
    uint32 frameAlignment = 0;
    const FrameLayout* frameLayout = nullptr;
};

// 선언 subobject 하나의 연산이다(Docs/Design/Prefab 10.2절 — TypeSchema::subobjects와 같은 수·순서,
// 펼친 표). field는 소유 객체 안 소유 필드(ObjectRef<T>)의 주소를 돌려준다 — ObjectRuntime이 소유
// 타입을 모른 채 배선하고(ConstructionContext::CreateDeclaredSubobjects), 기본값 덮기 문맥이 멤버
// 포인터를 항목에 맞춘다(SubobjectDefaultsContext::With). owner는 이 타입 또는 파생 객체여야 한다.
// 손 함수표 타입(Sparks 클래스)은 field 대신 referenceSlot에 소유 필드인 런타임 참조 칸 번호를 둔다
// (Docs/Design/ExternalFieldStorage.ko.md XF-D36 — 둘 중 정확히 하나, 칸이면 field는 null).
struct RuntimeSubobjectOps {
    Guid id;
    void* (*field)(Object& owner) noexcept = nullptr;
    uint32 referenceSlot = NoReferenceSlot;
};

// 스크립트 재정의 함수 하나의 기반 구현 호출이다(Docs/Design/ScriptRuntime/40-EI10-Plan.ko.md
// e10-D3·e10-D4). invoke는 RuntimeFunctionOps::invoke와 같은 계약(대상 해석 → frame 인자 → 결과·
// 실패 코드)으로, 대리의 직접 기반 C++ 구현을 비가상으로 부른다(가장 가까운 C++ 구현).
// functionId는 재정의 함수 ID다(IR-D14 interface 구현 override는 interface 함수 ID).
struct RuntimeScriptBaseCall {
    Guid functionId{};
    Result<void> (*invoke)(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle self, void* frame) noexcept = nullptr;
};

// 생성 대리 클래스 ScriptProxy<X>의 연산이다(40-EI10-Plan.ko.md 33.6절 a-D5·a-D6). construct·
// destroy는 클래스 construct·destroy와 같은 계약으로 대리 객체를 만들고 부순다(X가 추상이어도
// 있다). 스크립트 클래스 등록은 기반의 이 칸을 물려받고 construct·destroy를 이것으로 쓴다.
// baseCalls는 사슬의 본문 있는 ScriptOverridable 함수마다 하나다(등록이 완전성을 보고 깊게
// 복사한다). 셋 다 비면 대리가 없다(재정의 함수가 없는 클래스, native 파생).
struct RuntimeScriptProxyOps {
    Object* (*construct)(void*, Allocator&) noexcept = nullptr;
    void (*destroy)(Object*) noexcept = nullptr;
    Span<const RuntimeScriptBaseCall> baseCalls{};
};

// 생성·추적·소멸 콜백은 noexcept이며 Registry 잠금 밖에서 실행된다.
// Trace는 읽기만 수행한다. 콜백 중 생성·간선 변경·수집 재진입은 Busy로 거부한다.
// lease 반환과 통계 조회는 허용한다. 활성 ConstructionContext의 롤백/소멸 재진입은 금지한다.
// 동적 모듈의 함수 포인터를 제공한다면 module로 코드 수명도 유지해야 한다.
struct RuntimeTypeOps {
    usize size = 0;
    usize alignment = 0;
    const void* nativeType = nullptr;
    Object* (*construct)(void*, Allocator&) noexcept = nullptr;
    void (*destroy)(Object*) noexcept = nullptr;
    void (*trace)(const Object&, TraceVisitor&) noexcept = nullptr;
    ModuleLease module;
    // 등록 시 배열 자체도 깊게 복사한다. callback 코드 수명은 위 module이 보존한다.
    Span<const RuntimeFieldOps> fields;
    // 기반 C++ 타입의 NativeTypeKey다. Resolve<기반>이 Object*에서 기반 포인터로 static_cast하는
    // 근거이므로, 등록 타입이 이 기반을 단일 public 비가상 상속한다는 것을 설정하는 쪽이 컴파일 시
    // 보증해야 한다(RegisterNativeClass·메타 생성 코드는 static_assert(IsBaseOfV)를 거친다).
    // 수동 함수표에서 임의로 설정하지 않는다. TypeRegistry는 기반 레코드 일치·크기·정렬 하한만
    // 검사한다.
    const void* nativeBaseType = nullptr;
    // 기본 수동 Trace는 owner 전용이다. side effect 없는 generated Trace만 명시 opt-in한다.
    bool parallelTraceSafe = false;
    // trace가 강한 간선을 방문할 수 있는지다. false(잎 타입)면 GC marker가 이 타입 객체를 표식만
    // 하고 trace를 부르지 않는다(Outer 간선은 Registry가 따로 따라간다 — Docs/Design/
    // GarbageCollectionScale.ko.md M2). 기본값 true가 안전하다. 메타 생성 코드(참조·struct·배열·맵
    // 필드가 없는 클래스)와 RegisterNativeClass(사슬에 Trace가 없고 리플렉션 조상도 잎)만 false로
    // 둔다. 함수표를 직접 만드는 쪽은 trace가 아무것도 방문하지 않을 때만 false로 한다. Debug는
    // Commit 검증에서 잎 타입이 간선을 방문하면 Fatal로 멈춘다.
    bool hasStrongReferences = true;
    // 모든 영속 필드와 모든 강한 간선이 typed metadata에 포함된 경우만 true다. ROCKS_NATIVE 멤버는
    // 영속 필드가 아니고 강한 참조를 담을 수 없으므로(MetaCompiler RMC2205·생성 static_assert) 생성
    // 타입은 계속 true다. graph serializer는 이 선언 없는 수동/부분 metadata를 완전한 객체로
    // 저장하지 않는다. true면 trace도 Registry API로 쓰는 모든 참조(ObjectRef·컨테이너 원소)를
    // 방문해야 한다 — 패키지 정책 ObjectRegistry는 이 선언이 있는 타입만 만든다(관찰자 계수가
    // 편집은 Registry API로, Commit·Discard는 trace로 센다).
    bool completeFieldLayout = false;
    // 영속 필드 배치가 리플렉션 조상의 완전한 배치(completeFieldLayout)와 같다는 선언이다 —
    // RegisterNativeClass가 리플렉션 조상이 있는 native 파생에 둔다(native 파생은 영속 상태를
    // 더하지 않는다 — Object/NativeClass.h, Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.6절).
    // graph 저장· 복원은 이 타입을 completeFieldLayout 타입처럼 받는다(빌린 조상 필드만 쓰고 읽는다
    // — 파생의 C++ 멤버와 손 Trace 간선은 저장하지 않고 생성자 값이다). 강한 간선 선언은 아니므로
    // 패키지 정책 Registry·GC 클러스터·클래스 기본값 레코드는 여전히 completeFieldLayout만
    // 본다(클래스 기본값이 없어 노드 Record는 전체 값이다). 등록은 completeFieldLayout과 같은 필드
    // 수·codec 검사를 한다.
    bool ancestorFieldLayout = false;
    // 모든 필드 encode thunk가 생성 코드(detail::EncodeGeneratedField·EncodeBitfieldField)이거나
    // 객체 밖 필드(엔진 dispatcher — 원본 모드에서 host 초기값을 읽는다, ExternalFieldStorage
    // XF-D10)인지다 — 문맥의 원본 모드(FieldEncodeContext::RawSource)로 Registry 밖 인스턴스를 읽을
    // 수 있다. 메타 생성 코드만 true로 두고, 손으로 만든 함수표는 false다(클래스 기본값 레코드가
    // 없어 전부 저장한다 — Docs/Design/RuntimeClassMetadata.ko.md 'A5a 레코드', 판정은 base 사슬
    // 전체 — TypeLease::HasGeneratedFieldCodecs).
    bool generatedFieldCodecs = false;
    // 참조 위치 표(M3, Docs/Design/GarbageCollectionScale.ko.md 3.4절)를 만드는 함수다(선택). 객체
    // 하나를 받아 강한 간선 칸(ObjectRef·ObjectRefArray 멤버)의 위치를 builder에 알린다. 있으면
    // Registry가 타입마다 첫 객체에서 표를 한 번 만들고 GC 표식이 trace 대신 표의 위치에서 handle을
    // 읽는다. 표는 trace와 같은 간선을 같은 순서로 방문해야 한다(Debug 표식이 대조한다). 생성
    // 코드가 만들고(리플렉션 클래스), 표로 나타낼 수 없는 필드가 있으면 builder.Unsupported()로
    // trace에 남는다.
    void (*referenceLayout)(const Object&, detail::ReferenceLayoutBuilder&) noexcept = nullptr;
    // 리플렉션 함수 연산이다(TypeSchema::functions와 같은 수·순서 — Docs/Design/
    // FunctionReflection.ko.md FD10). 등록이 배열을 깊게 복사한다(함수 포인터·값 ops 표는 module이
    // 수명을 보존한다).
    Span<const RuntimeFunctionOps> functions{};
    // 리플렉션 이벤트 필드 연산이다(schema의 FieldKind::Event 필드와 같은 수·순서 — 상속 필드
    // 포함, Docs/Design/EventReflection.ko.md ED15). 이벤트 필드에는 RuntimeFieldOps가 없다. 등록이
    // 배열과 매개변수 연산 배열을 깊게 복사한다.
    Span<const RuntimeEventOps> events{};
    // 선언 subobject 연산이다(TypeSchema::subobjects와 같은 수·순서 — 펼친 표, Docs/Design/Prefab
    // 10.2절). 등록이 배열을 깊게 복사한다.
    Span<const RuntimeSubobjectOps> subobjects{};
    // 이 클래스가 선언한 subobject 기본값 덮기다(static InitSubobjectDefaults — 자기 선언만, 없으면
    // null). base 것을 부르지 않는다 — 런타임이 base 체인(가장 먼 base 먼저)을 걸으며 부른다
    // (Docs/Design/Prefab 10.2절). World 없이 값만 설정한다(생성자 결정성 계약과 같다).
    Result<void> (*initSubobjectDefaults)(SubobjectDefaultsContext&) noexcept = nullptr;
    // 소유 구조 클래스 지정자(SubobjectList·SubobjectRoot·SubobjectAttach) 필드의 주소 접근자다
    // (Docs/Design/Prefab 10.3절). 그 지정자를 **선언한 클래스**만 싣고(필드가 private일 수 있어
    // 파생이 접근하지 못한다), ConstructionContext가 base 사슬을 걸어 처음 만나는 접근자를 쓴다.
    // 순서대로 ObjectRefArray<T>·ObjectRef<T>·WeakObjectRef<T> 객체의 주소다(셋 다
    // standard-layout이라 첫 멤버 — 배열 저장소·handle — 와 주소가 같다).
    void* (*subobjectListAccess)(Object& owner) noexcept = nullptr;
    void* (*subobjectRootAccess)(Object& owner) noexcept = nullptr;
    void* (*subobjectAttachAccess)(Object& owner) noexcept = nullptr;
    // 편집 hook이다(Docs/Design/ChangeNotification.ko.md CN-D17 — 에디터 데이터 빌드의 생성 코드가
    // 채운다, 게임 빌드는 비어 있다). 빈 칸은 등록이 기반 레코드에서 물려받는다.
    struct EditHookOps {
        Result<void> (*beforeEdit)(Object&, const EditChange&) noexcept = nullptr;
        void (*afterEdit)(Object&, const EditChange&) noexcept = nullptr;
        void (*afterUndo)(Object&, const UndoEvent&) noexcept = nullptr;
        bool (*canEdit)(const Object&, const EditQuery&) noexcept = nullptr;
        // native 편집 데이터 짝이다(CN-D30 — 리플렉션 밖 데이터를 구조 스냅샷·복제에 싣는다, 둘 다
        // 있거나 둘 다 없다 — 등록이 짝 하나를 InvalidArgument로 거부하고, 둘 다 없으면 기반 짝을
        // 함께 물려받는다).
        Result<void> (*writeNativeEditData)(const Object&,
                                            NativeEditDataWriter&) noexcept = nullptr;
        Result<void> (*readNativeEditData)(Object&, NativeEditDataReader&) noexcept = nullptr;
        // 편집 동반 필드다(CN-D31 — AfterEdit가 함께 쓰는 최상위 필드를 편집 전에 알린다).
        Result<void> (*collectEditCompanions)(const Object&, EditCompanions&) noexcept = nullptr;
    };

    EditHookOps editHooks{};
    // 쿠킹 레벨 데이터 hook이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절 — 모든 빌드의
    // 칸, 생성 코드가 형의 ReadCookedLevelData를 싣는다). 레벨 로드가 편입 전에 행의 쿠킹 byte를
    // 넘긴다. 빈 칸은 등록이 기반 레코드에서 물려받는다.
    Result<void> (*readCookedLevelData)(Object&, CookedLevelDataReader&) noexcept = nullptr;
    // host instance 수명 hook이다(Docs/Design/ExternalFieldStorage.ko.md XF-D6). attach·release는
    // 함께 두고(context만은 안 된다), 사슬에 객체 밖 필드가 있는 구체 클래스는 필수다 — 객체 밖
    // 필드가 없는 클래스도 둘 수 있다(필드 없는 스크립트 클래스의 VM instance). 위반은 등록
    // InvalidArgument다.
    RuntimeExternalInstanceOps externalInstance{};
    // 런타임 참조 칸 수다(Docs/Design/ExternalFieldStorage.ko.md XF-D33 — 기반 사슬 칸 포함, 기본
    // 0). 손 함수표 타입(Sparks 클래스)이 native 크기 뒤에 강한 ObjectRef 칸을 붙인다: Registry가
    // 칸을 저장소 꼬리(detail::ReferenceSlotStart)에 두고 native 생성자 직후 null로 채우며, trace·
    // GC 표식·참조 위치 표가 ops.trace 뒤 칸을 방문한다(클래스 기본값 레코드의 Registry 밖 임시
    // 인스턴스도 같은 배치에 칸을 null로 둔다 — 32.57절 c5b3-D1). 칸이 있으면 hasStrongReferences가
    // 참이어야 하고 MaxReferenceSlots 이하다. 칸이 있는 기반의 파생은 size·alignment를 바꾸지 않고
    // 칸 수는 기반 이상이다(칸 k의 위치가 사슬 안에서 하나다). 위반은 등록 InvalidArgument
    // (상한은 CapacityExceeded)다.
    uint32 referenceSlotCount = 0;
    // 이 클래스의 옛 스키마 버전 Record를 올리는 마이그레이션이다(선택 — Docs/Design/Prefab/
    // 27-Pf7g0ClassMigrate.ko.md G2·G3, 계약은 RecordMigration). 생성 코드는 클래스가 직접 선언한
    // `static Migrate`를 싣는다. graph 로드는 저장 버전이 낮은 노드에 로드 옵션 migrate를 먼저
    // 묻고(Unsupported면 다음으로) 이 칸을 쓴다. 조상 배치 타입(ancestorFieldLayout — native
    // 파생)은 스키마 버전이 조상 것이므로 칸이 비었으면 등록이 기반 레코드의 칸을 물려준다.
    // 자기 Version을 가진 리플렉션 파생과 손 함수표는 물려받지 않는다.
    RecordMigration migrate = nullptr;
    // 스크립트 재정의 대리 연산이다(RuntimeScriptProxyOps — 40-EI10-Plan.ko.md 33.6절 a-D6).
    RuntimeScriptProxyOps scriptProxy{};
};

namespace detail {

// 런타임 참조 칸 하나의 저장 형식이다(handle 하나 — standard-layout ObjectRef<Object>).
inline constexpr usize ReferenceSlotSize = sizeof(ObjectHandle);
inline constexpr usize ReferenceSlotAlignment = alignof(ObjectHandle);

// 저장소 시작에서 첫 런타임 참조 칸까지의 거리다(XF-D33 — native 크기를 칸 정렬로 올린다).
inline usize ReferenceSlotStart(const RuntimeTypeOps& ops) noexcept {
    return (ops.size + ReferenceSlotAlignment - 1) & ~(ReferenceSlotAlignment - 1);
}

// 객체 저장소의 크기다(native 크기 + 런타임 참조 칸). 할당과 소유자 저장소 범위 검사가 쓴다.
inline usize ObjectStorageSize(const RuntimeTypeOps& ops) noexcept {
    return ops.referenceSlotCount == 0
               ? ops.size
               : ReferenceSlotStart(ops) + usize(ops.referenceSlotCount) * ReferenceSlotSize;
}

// 객체 저장소의 정렬이다.
inline usize ObjectStorageAlignment(const RuntimeTypeOps& ops) noexcept {
    return ops.referenceSlotCount != 0 && ops.alignment < ReferenceSlotAlignment
               ? ReferenceSlotAlignment
               : ops.alignment;
}

} // namespace detail

// 런타임 참조 칸 slot을 필드 fieldId로 내보이는 함수표다(Docs/Design/ExternalFieldStorage.ko.md
// XF-D35). read(게시 객체 — 칸 handle을 FieldValue::reference로), write·writeStaged(Registry·
// 트랜잭션 SetReference — 대상은 스키마 기대 타입의 파생이어야 한다, 아니면 TypeMismatch),
// encode·decode(EncodeThroughFieldValue·DecodeThroughFieldValue — 원본 모드 encode는 null 참조,
// 클래스 기본값 레코드의 임시 인스턴스, Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.57절
// c5b3-D2)를 싣고 경로 thunk는 없다. 필드
// 스키마는 ObjectReference 단일 값이어야 한다(등록이 본다). 반환값은 값 복사로 등록에 넘긴다.
//
// 사용 예(Sparks 클래스의 소유 component 필드 — 칸 0):
//   ops.fields = ...; // 그 가운데 하나가 MakeReferenceSlotFieldOps(fieldId, 0)
//   ops.referenceSlotCount = 1;
ROCKS_OBJECTRUNTIME_API RuntimeFieldOps MakeReferenceSlotFieldOps(Guid fieldId,
                                                                  uint32 slot) noexcept;

// noexcept T(Allocator&)가 있으면 registry allocator를 주입하고, 없으면 noexcept T()를 사용한다.
// Abstract 메타데이터는 생성 callback 없이 등록하고 생성 시도는 Unsupported로 거부한다.
// 실패 가능한 초기화는 생성자 밖의 ConstructionContext 단계에서 처리한다.
// Trace가 없는 타입은 강한 간선이 없는 것으로 취급한다. 메타데이터 자동 추적은 없다.
template <class T, bool Abstract = IsAbstractV<T>>
RuntimeTypeOps MakeRuntimeTypeOps(ModuleLease module = {}) noexcept {
    static_assert(IsBaseOfV<Object, T>);
    static_assert(
        Abstract || IsNothrowConstructibleV<T, Allocator&> || IsNothrowConstructibleV<T>,
        "Object types need `explicit T(Allocator&) noexcept` or `T() noexcept`; a derived "
        "class whose base takes Allocator& must forward it (e.g. `using Super::Super;`)");
    static_assert(IsNothrowDestructibleV<T>, "Object types need a noexcept destructor");

    RuntimeTypeOps ops;
    ops.size = sizeof(T);
    ops.alignment = alignof(T);
    ops.nativeType = NativeTypeKey<T>();
    if constexpr (!Abstract) {
        ops.construct = [](void* memory, Allocator& allocator) noexcept -> Object* {
            if constexpr (IsConstructibleV<T, Allocator&>) {
                static_assert(IsNothrowConstructibleV<T, Allocator&>);
                return ::new (memory) T(allocator);
            } else {
                return ::new (memory) T();
            }
        };
    }

    ops.destroy = [](Object* object) noexcept { static_cast<T*>(object)->T::~T(); };
    ops.trace = [](const Object& object, TraceVisitor& visitor) noexcept {
        if constexpr (requires(const T& value) { value.Trace(visitor); }) {
            static_assert(noexcept(static_cast<const T&>(object).Trace(visitor)));
            static_cast<const T&>(object).Trace(visitor);
        }
    };
    ops.module = Move(module);
    return ops;
}

// 리플렉션 struct 등록 정보(RuntimeStructOps)의 타입 공통 칸을 채운다(Docs/Design/
// ReflectionFoundations.ko.md 4.6절). MetaCompiler 생성 코드 GeneratedType<S>::Ops가 부르고 trace·
// migrate·requiresWorldOnlyOwner·fields는 생성 코드가 채운다(migrate는 struct가 Migrate를 선언했을
// 때
// `&S::Migrate` — 생성 특수화는 ROCKS_GENERATED_BODY의 friend이므로 private Migrate도 연결되고,
// 시그니처가 다르면 컴파일 오류다). 채우는 것: size·alignment·nativeType, construct(noexcept
// S(Allocator&)가 있으면 allocator를 주입하고 없으면 noexcept S()), destroy, swap(nothrow 이동이
// 있을 때), module. copy는 생성 코드가 GeneratedType<S>::CopyValue로 채운다.
//
// 리플렉션 struct와 배열 원소의 일반 규칙(7.1절): 이동된(moved-from) 값의 소멸자는 allocator를
// 부르지 않는다(NATIVE 멤버 포함 — String·Array처럼 버퍼를 넘겨주고 비어야 한다). 경로 연산의 원소
// 삭제·비우기(원소를 지역으로 옮겨 뺀 뒤 게시하고 소멸), Array::TryEmplaceAt의 용량 안 삽입과
// TryRemoveAt의 원소 이동이 이것에 기대어 게시 전에 allocator 콜백이 끼지 않게 한다.
//
// 사용 예(생성 코드가 내는 형태):
//   auto ops = MakeRuntimeStructOps<BulkDataRef>(Move(module));
//   ops.fields = Span<const RuntimeStructFieldOps>(fields, 3);
template <class S>
RuntimeStructOps MakeRuntimeStructOps(ModuleLease module = {}) noexcept {
    static_assert(!IsBaseOfV<Object, S>, "Reflected structs are values, not Object types");
    static_assert(IsNothrowConstructibleV<S, Allocator&> || IsNothrowConstructibleV<S>,
                  "Reflected structs need `explicit S(Allocator&) noexcept` or `S() noexcept`");
    static_assert(IsNothrowDestructibleV<S>, "Reflected structs need a noexcept destructor");

    RuntimeStructOps ops;
    ops.size = sizeof(S);
    ops.alignment = alignof(S);
    ops.nativeType = NativeTypeKey<S>();
    ops.construct = [](void* memory, Allocator& allocator) noexcept {
        if constexpr (IsConstructibleV<S, Allocator&>) {
            static_assert(IsNothrowConstructibleV<S, Allocator&>);
            ::new (memory) S(allocator);
        } else {
            ::new (memory) S();
        }
    };
    ops.destroy = [](void* memory) noexcept { static_cast<S*>(memory)->S::~S(); };
    if constexpr (IsNothrowMoveConstructibleV<S> && IsNothrowMoveAssignableV<S>) {
        ops.swap = [](void* first, void* second) noexcept {
            S& left = *static_cast<S*>(first);
            S& right = *static_cast<S*>(second);
            S held(Move(left));
            left = Move(right);
            right = Move(held);
        };
    }

    ops.module = Move(module);
    return ops;
}

} // namespace rocks
