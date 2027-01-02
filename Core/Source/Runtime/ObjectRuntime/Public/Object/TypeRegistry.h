#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/PropertyBagLayouts.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Platform/Sync.h>

namespace rocks {

class TypeRegistry;
class FunctionHandle;
class TemporaryRegistryBinder;

// 리플렉션 타입 이름의 마지막 "::" 뒤다(UE GetNameSafe(Class)처럼 namespace 없는 이름). "::"가
// 없으면 name 그대로다. 결과는 name의 문자열을 가리킨다.
//
// 사용 예:
//   ShortTypeName("rocks::ai::EnvTestPurpose"); // "EnvTestPurpose"
ROCKS_OBJECTRUNTIME_API StringView ShortTypeName(StringView name) noexcept;

struct TypeRegistrationToken {
    uint64 registry = 0;
    uint32 generation = 0;
    TypeId type = {};
};

// registeredTypes·leases는 현재 revision 레코드만 센다. retiredTypes·retiredLeases는 옛 revision
// 레코드(Docs/Design/TypeRevision.ko.md TR-D4)와 그 lease이고, boundToRetired는 base나 선언
// subobject 타입·필드 대상(값·원소·key)이 옛 revision인 현재 레코드 수다(TR-D7 — 핫 리로드 묶음
// 뒤 0이어야 한다).
struct TypeStats {
    uint32 registeredTypes = 0;
    uint32 leases = 0;
    uint32 retiredTypes = 0;
    uint32 retiredLeases = 0;
    uint32 boundToRetired = 0;
};

// 등록된 타입 하나의 정체성과 스키마 버전이다(TypeRegistry::ListTypeVersions). enum은 스키마
// 버전이 없어 0이다.
struct TypeVersionEntry {
    TypeId type{};
    TypeKind kind = TypeKind::Class;
    uint32 version = 0;
    // 스크립트 프로그램이 등록한 타입인지다(TypeFlags::Script·EnumFlags::Script).
    bool script = false;
};

// 등록·해제·Shutdown은 생성 스레드 전용이다. Acquire/Stats/lease 계수는 잠금으로 보호한다.
// Allocator는 Registry보다 오래 살아야 하며 소멸 전 모든 lease를 반환해야 한다. Allocator는 스레드
// 안전해야 한다(클래스 기본값 게시 — TypeLease::ResolveClassDefaults — 가 생성 스레드 밖에서도
// 할당한다, Docs/Design/RuntimeClassMetadata.ko.md 'A5a 레코드').
// 콜백 코드는 입력 계약을 신뢰한다. 임의 플러그인의 메모리 안전성을 검증하지 않는다.
class ROCKS_OBJECTRUNTIME_API TypeRegistry {
public:
    explicit TypeRegistry(Allocator& allocator) noexcept;
    ~TypeRegistry();
    TypeRegistry(const TypeRegistry&) = delete;
    TypeRegistry& operator=(const TypeRegistry&) = delete;

    // 입력 버퍼는 호출 동안 유효해야 한다. 실패하면 기존 등록 상태를 유지한다.
    // ops는 값으로 소유권을 넘기므로 등록 실패 시에도 그 ModuleLease는 정리된다.
    // 주요 실패: 클래스 플래그(Abstract·WorldOnly)가 아닌 비트(struct 전용 Atomic 포함)·참조
    // (ObjectReference·SoftObjectReference — 배열이면 원소)가 아닌 필드의 Required·참조·Enum·
    // Struct가 아닌 대상 형식의 type·type이 없는 Enum·Struct 필드·범위 밖 값 종류·배열이 아닌
    // 필드의 비어 있지 않은 element·maxElements·FieldKind와 대상 형식의
    // 불일치(소프트 참조·Enum·Struct는 FieldKind::Value)·Enum·Struct 대상에 없거나 그 밖의 필드에
    // 있는 valueNativeType·ASCII 식별자가 아닌 도구 이름·WorldOnly base의 파생에 WorldOnly 없음·
    // WorldOnly 소유자를 요구하는 struct(원소 포함)를 WorldOnly가 아닌 클래스에 둠·Struct·Array
    // 필드의 read·write·writeStaged·Transient가 아닌 Struct·Array 필드의 codec 없음은
    // InvalidArgument다. Array 필드(B5, Docs/Design/ReflectionFoundations.ko.md 5.6절)는 value =
    // {Array, 0}, element는 성질 표의 Array 원소 종류(스칼라·Int8·Int16·Guid·Utf8String·Name·
    // ObjectReference·WeakObjectReference·ClassReference·Enum·Struct·AssetId·SoftObjectReference·
    // Digest256 — Opaque·Array 거부, ClassReference는 element.type 필수), maxElements ∈ [1,
    // MaxArrayElements]이고, 참조 struct 원소(StructRefArray)는 Registry 컨테이너를 담지 않아야
    // 한다(위반은 InvalidArgument). 같은 ID(다른 종류 포함)·같은 필드 ID·대소문자 무시로 같은 실효
    // 도구 이름(toolName 또는 name)은 AlreadyExists, base나 대상 enum·struct 미등록은 NotFound,
    // base 필드와 다른 상속 필드 서술(값·원소 형식·maxElements·도구 이름 포함)·종류가 다른 레코드를
    // 가리키는 대상·native 키가 다른 대상은 TypeMismatch다. 대상 enum·struct(원소 포함)는 이
    // 타입이 등록되어 있는 동안 의존으로 붙잡힌다(그 레코드의 Unregister는 Busy). 타입 도구
    // 이름(TypeSchema::toolName — 리플렉션 B9d2)은 비어 있거나 IsTypeToolName을 만족해야 하고
    // (InvalidArgument), 비어 있지 않으면 등록된 클래스·struct의 도구 이름과 대소문자 무시로 달라야
    // 한다(AlreadyExists). ClassReference 필드(배열이면 원소)의 Base 클래스 ID는 의존으로 붙잡지
    // 않는다 — 강한 참조의 기대 타입처럼 쓰기·저장·복원 때 조회하므로 자기 자신·아직 등록되지 않은
    // 파생 클래스를 Base로 둘 수 있다(Docs/Design/ReflectionExtensions.ko.md 5.2절).
    Result<TypeRegistrationToken> Register(const TypeSchema&, RuntimeTypeOps) noexcept;

    // 같은 TypeId 클래스의 새 revision을 등록한다(Docs/Design/TypeRevision.ko.md TR-D2 — Sparks
    // 핫 리로드). current는 그 ID의 현재 revision token이고, schema는 같은 ID이며 Register의 모든
    // 검사를 거친다(base·필드·함수·subobject·구현 표·도구 이름이 달라도 된다 — 도구 이름 충돌은 옛
    // revision 자신을 빼고 본다). 성공하면 색인(ID·도구 이름)이 새 레코드를 가리키고 옛 레코드는
    // retired가 된다: 조회(Acquire·FindFunction·base 해석)는 새 revision만 보고, 옛 lease는 schema·
    // ops·기본값을 계속 쓰며, 옛 token은 무효다(Unregister는 StaleHandle). 옛 레코드는 lease·의존이
    // 0이 되면 CollectRetired가 해제한다(이 호출도 끝에 회수한다). 새 객체는 현재 revision으로만
    // 만든다(생성은 TypeId로 현재 revision을 얻는다).
    //
    // 오류: 소유 스레드 WrongThread, current가 이 Registry의 그 ID 현재 revision token이 아님
    // StaleHandle(schema.id와 다르면 InvalidArgument), 클래스가 아닌 레코드 Unsupported, 그 밖은
    // Register와 같다.
    //
    // 사용 예(핫 리로드가 스크립트 클래스를 다시 등록한다):
    //   auto next = types.RegisterRevision(token, newSchema, Move(newOps));
    //   if (next) { token = next.Value(); }
    Result<TypeRegistrationToken> RegisterRevision(TypeRegistrationToken current,
                                                   const TypeSchema& schema,
                                                   RuntimeTypeOps ops) noexcept;

    // 같은 TypeId struct·enum의 새 revision을 등록한다(TR-D2 개정 5 — Sparks enum·struct 선언
    // 변경, ScriptRuntime 29장 32.13절). 검사는 RegisterStruct·RegisterEnum과 같고, ID·도구 이름·
    // native 키 충돌은 옛 revision 자신을 빼고 본다(native 키는 바뀌어도 된다 — 세 색인을 잠금 한
    // 번 안에서 바꾼다). 옛 revision을 필드 대상·base로 쓰는 현재 레코드는 옛 레코드를 계속
    // 붙잡으므로 (TR-D7) host가 같은 묶음에서 그들도 다시 등록한다(Stats().boundToRetired가 0이 될
    // 때까지).
    //
    // 오류: 소유 스레드 WrongThread, current가 그 ID 현재 token이 아님 StaleHandle(schema.id와
    // 다르면 InvalidArgument), 현재 레코드의 종류가 overload와 다름 Unsupported, 그 밖은
    // RegisterStruct·RegisterEnum과 같다.
    //
    // 사용 예(핫 리로드가 Sparks struct를 다시 등록한 뒤 그것을 쓰는 클래스를 다시 등록한다):
    //   auto pair = types.RegisterRevision(pairToken, pairSchema, Move(pairOps));
    //   auto owner = types.RegisterRevision(ownerToken, ownerSchema, Move(ownerOps));
    Result<TypeRegistrationToken> RegisterRevision(TypeRegistrationToken current,
                                                   const TypeSchema& schema,
                                                   RuntimeStructOps ops) noexcept;
    Result<TypeRegistrationToken> RegisterRevision(TypeRegistrationToken current,
                                                   const EnumSchema& schema,
                                                   RuntimeEnumOps ops) noexcept;

    // 가장 최근 revision 등록을 정확히 되돌린다(TR-D2 개정 6 — 핫 리로드 묶음 등록이 중간에
    // 거부될 때, ScriptRuntime 29장 32.15절 b4b-D1). current는 그 ID의 현재 token, previous는 같은
    // ID의 retired revision lease다(호출자가 쥐어 회수되지 않았다). 현재 레코드를 색인(ID·도구
    // 이름·native 키)에서 떼어 해제하고 previous 레코드를 다시 현재로 둔다(revision 번호 그대로).
    // 돌려주는 값은 previous 레코드의 token이다 — 옛 token이 다시 유효하다. 클래스·struct·enum을
    // 모두 받는다. 현재 레코드에 lease·의존이 남으면 안 된다(되돌리는 쪽이 준비 기록의 lease와 그
    // 뒤에 등록한 의존 레코드를 먼저 놓는다 — 의존자부터 역순으로 되돌린다).
    //
    // 오류: 소유 스레드 WrongThread, current가 그 ID 현재 token이 아님 StaleHandle, previous가 같은
    // ID의 retired 레코드가 아님 InvalidArgument, 현재 레코드에 lease·의존 Busy(lease 0인 묶음
    // 배치는 거두고 한 번 다시 한다 — Unregister와 같다), 옛 도구 이름·native 키를 그사이 다른
    // 레코드가 차지함 AlreadyExists, 색인 공간 할당 실패 OutOfMemory.
    //
    // 사용 예(묶음의 두 번째 등록이 거부되어 첫 revision을 되돌린다):
    //   auto old = types.Acquire(id);                      // 되돌릴 대상
    //   auto next = types.RegisterRevision(token, schema, Move(ops));
    //   ... // 다음 등록 거부
    //   auto back = types.RevertRevision(next.Value(), old.Value());
    //   token = back.Value();                               // 옛 token과 같다
    Result<TypeRegistrationToken> RevertRevision(TypeRegistrationToken current,
                                                 const TypeLease& previous) noexcept;

    // lease와 의존이 모두 반환된 옛 revision 레코드를 해제하고 그 수를 돌려준다(TR-D4 — 해제가
    // 다른 옛 레코드의 의존을 0으로 만들면 이어서 해제한다). lease는 어느 스레드에서나 반환되므로
    // 해제는 소유 스레드의 이 호출이 결정적으로 한다. RegisterRevision·Unregister도 끝에 부른다.
    //
    // 오류: 소유 스레드 WrongThread, 등록·해제 진행 중 Busy.
    Result<usize> CollectRetired() noexcept;

    // id 타입의 revision 레코드가 아직 있는지다(현재이거나, retired이고 CollectRetired가 아직
    // 해제하지 않았다 — ScriptRuntime 29장 32.7절 b-D6: 옛 revision의 함수표 context를 쥔 host가
    // 언제 놓을지 본다). 잠금 안에서 보지만 다른 스레드의 회수는 소유 스레드만 하므로 소유 스레드의
    // 답은 다음 CollectRetired까지 유효하다.
    //   if (!types.HasRevision(id, oldRevision)) { /* 옛 context를 놓는다 */ }
    bool HasRevision(TypeId id, uint32 revision) const noexcept;

    // 리플렉션 enum을 등록한다(생성 코드는 GeneratedType<E>::Register). 입력 버퍼는 호출 동안
    // 유효해야 하며 이름·열거자 바이트를 깊게 복사한다. 실패하면 기존 등록 상태를 유지하고 ops의
    // ModuleLease는 정리된다. 주요 실패: id 0·빈 이름·UTF-8이 아닌 이름·지원하지 않는
    // underlying(정수 8종 UInt8·UInt16·UInt32·UInt64·Int8·Int16·Int32·Int64만 —
    // EnumUnderlyingRange)·알 수 없는 플래그·열거자 없음 또는 4096개 초과·ASCII 식별자가 아닌
    // 열거자 이름·[A-Za-z0-9_]+가 아닌 도구 이름이나 접두·UTF-8이 아닌 표시 이름·underlying 범위 밖
    // 값(UInt64는 int64 최댓값까지)·Flags enum의 음수 값·nativeType null은 InvalidArgument, 같은
    // ID(다른 종류 포함)·같은 nativeType의 enum(다른 ID의 별칭)·같은 값(별칭)·접두 유무를 합쳐
    // 대소문자 무시로 같은 도구 이름은 AlreadyExists다.
    //
    // 사용 예:
    //   auto token = GeneratedType<TextureGroup>::Register(types);   // enum 먼저
    //   auto owner = GeneratedType<TextureSettings>::Register(types); // 그 enum을 쓰는 클래스
    Result<TypeRegistrationToken> RegisterEnum(const EnumSchema&, RuntimeEnumOps) noexcept;

    // 리플렉션 struct를 등록한다(Docs/Design/ReflectionFoundations.ko.md 4.6절, 생성 코드는
    // GeneratedType<S>::Register). 스키마는 클래스와 같은 TypeSchema이고 flags는 struct 플래그
    // TypeFlags::Atomic과 NetInput만 받는다(ROCKS_STRUCT(Atomic) — 뜻은 Meta/TypeSchema.h
    // TypeFlags, 조회는 StructView::IsAtomic). baseType은 리플렉션 base struct다(리플렉션 B9k —
    // 없으면 0): 먼저 등록되어 있어야 하고, fields가 base의 모든 필드를 같은 안정 ID·표현으로 펼쳐
    // 담아야 하며, base가 Atomic이면 파생도 Atomic이어야 한다(TypeLease::IsA가 이 사슬을 본다).
    // 입력 버퍼는 호출 동안 유효해야 하며 깊게 복사한다. 멤버 struct·enum·base
    // struct·InstancedStruct<Base>의 Base가 먼저 등록되어 있어야 하고 이 struct가 등록된 동안
    // 의존으로 붙잡힌다(그들의 Unregister는 Busy). 주요 실패:
    // - InvalidArgument: id 0, version 0, 자기 자신이 base, Atomic base 아래의 Atomic이 아닌 파생,
    //   담을 수 없는 InstancedStruct Base, Atomic이 아닌 플래그 비트(클래스 플래그 Abstract·
    //   WorldOnly 포함), 형식에 맞지 않는 타입 도구 이름(IsTypeToolName), 필드 서술 오류(Register와
    //   같은 규칙 — 배열 멤버 포함), Opaque 필드, 스키마와 1:1이 아닌 함수표, Transient가 아닌
    //   필드의 codec 없음, encode·decode 한쪽만, size·alignment·nativeType·construct·destroy 없음,
    //   trace와 강한 참조 멤버 (ObjectRefArray·StructRefArray 포함)의 유무 불일치, 깊이
    //   MaxStructDepth 초과(struct 원소 배열 멤버는 원소 깊이 + 1), Registry 컨테이너를 담는 참조
    //   struct 원소.
    // - AlreadyExists: 같은 ID(다른 종류 포함), 같은 nativeType의 struct, 같은 필드 ID, 대소문자
    //   무시로 같은 실효 도구 이름, 대소문자 무시로 같은 타입 도구 이름(Register와 같은 규칙 —
    //   클래스와 struct가 한 이름 공간이다).
    // - NotFound: 멤버 struct·enum·base struct·InstancedStruct Base 미등록. TypeMismatch: 종류·
    //   native 키가 다른 멤버 대상, struct가 아닌 base, base 필드를 같은 ID·표현으로 담지 않은
    //   파생.
    //
    // 사용 예:
    //   auto inner = GeneratedType<BulkDataRef>::Register(types);   // 멤버 struct 먼저
    //   auto owner = GeneratedType<TextureSource>::Register(types);  // 그것을 쓰는 타입
    Result<TypeRegistrationToken> RegisterStruct(const TypeSchema&, RuntimeStructOps) noexcept;

    // 리플렉션 interface를 등록한다(Docs/Design/InterfaceReflection.ko.md IR-D3, 생성 코드는
    // GeneratedType<I>::Register). interface는 객체를 만들지 않는 타입이라 레코드 종류가
    // TypeKind::Interface이고 AcquireValueType(id, TypeKind::Interface)로 연다. 스키마의 fields·
    // subobject 칸·editorOnlyFieldIds·withinType은 비어 있어야 하고, functions는 interface 함수
    // (IF1c — 인스턴스 함수만, EditorOnly 함수는 EditorOnly interface만)이며, flags는 EditorOnly·
    // NativeOnly만 받는다. baseType은 base interface다(없으면 0 — 먼저
    // 등록되어 있어야 하고 의존으로 붙잡힌다, EditorOnly·NativeOnly는 상속된다). 입력 버퍼는 호출
    // 동안 유효해야 하며 이름 바이트를 깊게 복사한다. 주요 실패:
    // - InvalidArgument: id 0, version 0, 빈 이름·UTF-8이 아닌 이름, 형식에 맞지 않는 타입 도구
    //   이름(IsTypeToolName), 위의 칸이 비어 있지 않음, 알 수 없는 플래그, 자기 자신이 base,
    //   nativeType null, base가 있는데 nativeBaseType이 null·base EditorOnly·NativeOnly를
    //   빠뜨림.
    // - AlreadyExists: 같은 ID(다른 종류 포함), 같은 nativeType의 interface, 대소문자 무시로 같은
    //   타입 도구 이름(클래스·struct·interface가 한 이름 공간이다).
    // - NotFound: base 미등록. TypeMismatch: interface가 아닌 base, base의 native 키와 다른
    //   nativeBaseType.
    //
    // 사용 예:
    //   auto damageable = GeneratedType<IDamageable>::Register(types); // interface 먼저
    //   auto actor = GeneratedType<Barrel>::Register(types);           // 구현 클래스(IF1b)
    Result<TypeRegistrationToken> RegisterInterface(const TypeSchema&,
                                                    RuntimeInterfaceOps) noexcept;

    // 클래스(TypeKind::Class) 레코드만 연다. Enum·Struct 레코드의 ID면 TypeMismatch, 없으면
    // NotFound다.
    Result<TypeLease> Acquire(TypeId) noexcept;

    // Enum·Struct·Interface 레코드를 연다. kind가 Class면 InvalidArgument(Acquire를 쓴다), 같은
    // ID의 다른 종류 레코드면 TypeMismatch, 없으면 NotFound다. lease가 있는 동안 그 레코드의
    // Unregister는 Busy다.
    //
    // 사용 예:
    //   auto lease = types.AcquireValueType(TypeIdOf<TextureGroup>(), TypeKind::Enum);
    //   if (lease) {
    //       const EnumSchema& schema = lease.Value().Enum();
    //       const EnumeratorSchema* value = FindEnumerator(schema, toolName);   // 도구 이름 조회
    //   }
    Result<TypeLease> AcquireValueType(TypeId, TypeKind kind) noexcept;

    // 참조 필드의 기대 타입 레코드를 연다(Docs/Design/ScriptRuntime/09-EI2f10.ko.md f10-D1):
    // 클래스나 interface(interface 대상 참조 — 대상은 그 interface를 구현한 클래스 객체). 다른
    // 종류의 레코드면 TypeMismatch, 없으면 NotFound다. 판정은 TypeLease::SatisfiesReference로 한다.
    //
    // 사용 예:
    //   auto expected = types.AcquireReferenceTarget(field.value.type);
    //   if (expected && !actual.SatisfiesReference(expected.Value())) { /* TypeMismatch */ }
    Result<TypeLease> AcquireReferenceTarget(TypeId) noexcept;

    // 리플렉션 struct 레코드를 native 키(NativeTypeKey<S>() — StructRefArray 원소를 지우는 호출자가
    // 넘기는 키)로 연다. 등록 규칙이 struct native 키를 유일하게
    // 하므로(같은 nativeType의 두 번째 struct는 AlreadyExists) 결과는 하나다. 관찰자 Registry가
    // StructRefArray 원소를 떼어 낼 때 그 원소만 trace하려고 RuntimeStructOps::trace를 얻는 데
    // 쓴다(Docs/Design/ObjectFoundations.ko.md 3절). lease가 있는 동안 그 레코드의 Unregister는
    // Busy다.
    //
    // 오류: nativeType이 null이면 InvalidArgument, 종료 뒤 ShuttingDown, 그 키의 struct가
    // 없으면(클래스· enum의 키 포함) NotFound, lease 계수 포화는 Overflow다.
    //
    // 사용 예:
    //   auto lease = types.AcquireStructByNative(NativeTypeKey<Slot>());
    //   if (lease && lease.Value().StructOps().trace != nullptr) {
    //       lease.Value().StructOps().trace(block, visitor);
    //   }
    Result<TypeLease> AcquireStructByNative(const void* nativeType) noexcept;

    // 타입 도구 이름(TypeSchema::toolName — 리플렉션 B9d2, Docs/Design/ReflectionExtensions.ko.md
    // 5.2절)으로 클래스·struct 레코드를 연다. ASCII 대소문자를 무시한다(등록이 그 규칙으로 유일하게
    // 한다). 에셋 명령의 `<Type>`·ClassRef 텍스트·InstancedStruct `_structType`·Sparks가 이 색인을
    // 쓴다. 조회는 잠금 안의 해시 색인이라 어느 스레드에서나 부를 수 있다. lease의 종류는
    // TypeLease::Kind로 본다. lease가 있는 동안 그 레코드의 Unregister는 Busy다.
    //
    // 오류: 빈 이름 InvalidArgument, 종료 뒤 ShuttingDown, 그 이름의 타입이 없으면(도구 이름 없이
    // 등록한 타입 포함) NotFound, lease 계수 포화 Overflow다.
    //
    // 사용 예:
    //   auto lease = types.AcquireByToolName(Span<const char>("Texture2D", 9));
    //   if (lease && lease.Value().Kind() == TypeKind::Class) { ... }
    Result<TypeLease> AcquireByToolName(Span<const char> toolName) noexcept;

    // namespace를 뺀 이름(ShortTypeName)이 name인 enum의 레코드를 연다. enum은 도구 이름 색인에
    // 없으므로 등록된 타입을 모두 훑는다: 사람이 보는 도구(스크립트 디버거의 값 표기)만 쓴다.
    //
    // 오류: 빈 이름 InvalidArgument, 종료 뒤 ShuttingDown, 없으면 NotFound, 다른 namespace의 같은
    // 이름이 둘 이상이면 AlreadyExists(하나를 고르지 않는다).
    //
    // 사용 예:
    //   auto lease = types.AcquireEnumByName(Span<const char>("DoorState", 9));
    //   if (lease) { const EnumSchema& states = lease.Value().Enum(); }
    Result<TypeLease> AcquireEnumByName(Span<const char> name) noexcept;

    // 파생 클래스 조회다(ClassRef 값 판정 — 5.2절): type이 등록된 클래스이고 base 자신이거나 그
    // 파생(스키마 사슬 TypeLease::IsA)이면 그 클래스의 lease를 준다. 추상 클래스도 받는다. 판정
    // 규칙은 detail::CheckClassReferenceLease(Object/ClassRef.h)와 같다.
    //
    // 오류: base 0 InvalidArgument, 종료 뒤 ShuttingDown, type 미등록 NotFound, type이 enum·struct
    // 레코드이거나 base의 파생이 아님 InvalidArgument, lease 계수 포화 Overflow다.
    //
    // 사용 예:
    //   auto lease = types.AcquireDerivedClass(stored, TypeIdOf<Pawn>());
    //   if (!lease) { return Result<void>::Failure(lease.Error()); }
    Result<TypeLease> AcquireDerivedClass(TypeId type, TypeId base) noexcept;

    // 클래스 type과 그 기반 체인에서 리플렉션 함수를 찾는다(ROCKS_FUNCTION — Docs/Design/
    // FunctionReflection.ko.md FD10). ID로 찾거나 실효 이름(도구 이름, 없으면 C++ 이름 — 대소문자
    // 무시)으로 찾는다. 클래스는 기반 체인 뒤에 구현 interface 함수(구현 표 순서)도 찾고(클래스의
    // 리플렉션 override가 같은 이름 interface 함수를 가린다), interface type은 interface 사슬에서
    // 찾는다(Docs/Design/InterfaceReflection.ko.md IR-D7). 돌려준 FunctionHandle은 함수를 선언한
    // 클래스·interface의 lease를 쥔다. interface 함수 handle로 호출하면 thunk가 대상 객체의 구현
    // 표에서 receiver를 찾는다(미구현 TypeMismatch). 클래스·interface가 아닌 레코드는 TypeMismatch,
    // 타입·함수가 없으면 NotFound, 종료 중 ShuttingDown이다. 이름은
    // StringView다(문자열 literal을 그대로 넘긴다 — Span<const char>는 literal의 끝 NUL까지 세어
    // 이름이 맞지 않았다). 정의는
    // FunctionCall.cpp(Object/FunctionCall.h를 include해 쓴다).
    //
    // 사용 예:
    //   auto function = types.FindFunctionByName(TypeIdOf<Door>(), "Open");
    Result<FunctionHandle> FindFunction(TypeId type, Guid functionId) noexcept;
    Result<FunctionHandle> FindFunctionByName(TypeId type, StringView name) noexcept;

    Result<bool> IsA(TypeId actual, TypeId expected) noexcept;
    // 등록을 푼다(소유 스레드 — 다른 스레드 WrongThread). lease·의존이 남으면 Busy, 옛 token은
    // StaleHandle이다. Busy면 lease 0인 매개변수 묶음 배치를 거두고 한 번 다시 한다(PropertyBags()
    // .Collect — 배치가 멤버 타입을 의존으로 붙잡으므로 묶음을 모두 놓은 모듈의 해제가 Busy가 되지
    // 않는다).
    Result<void> Unregister(TypeRegistrationToken) noexcept;
    // 신규 Acquire/Clone을 닫는다. lease가 남으면 Busy이며, 반환 후 다시 호출한다.
    // Busy를 무시한 Registry 파괴는 강제 해제 대신 즉시 종료한다. 닫기 전에 매개변수 묶음 배치를
    // 거둔다(PropertyBags().Collect) — 묶음 lease가 남아 배치가 남으면 닫지 않고 Busy다(그동안
    // Acquire는 열려 있다 — 묶음을 놓은 뒤 다시 부른다).
    Result<void> Shutdown() noexcept;
    TypeStats Stats() const noexcept;

    // 등록된 모든 타입의 (TypeId, 종류, 스키마 버전)을 TypeId 순으로 out에 채운다(out을 비운다 —
    // 쿠커의 타입 표 지문 등 전체 목록이 필요한 도구용). 등록·해제와 같은 소유 스레드 전용이라
    // 개수를 세고 잠금 밖에서 예약한 뒤 복사하는 사이에 목록이 바뀌지 않는다.
    //
    // 오류: 다른 스레드 WrongThread, Shutdown 뒤 ShuttingDown, 할당 실패(out은 빈다).
    //
    // 사용 예:
    //   Array<TypeVersionEntry> types(allocator);
    //   if (auto listed = registry.ListTypeVersions(types); !listed) { return listed; }
    Result<void> ListTypeVersions(Array<TypeVersionEntry>& out) const noexcept;

    // 매개변수 묶음 배치 표다(Docs/Design/StateTree/02-PropertyBag.ko.md 2.5절 — 묶음 struct를
    // 등록·회수한다). Shutdown이 먼저 거두고, 남은 묶음 lease가 있으면 Busy다.
    //
    // 사용 예:
    //   auto lease = types.PropertyBags().Acquire(descs.View());
    PropertyBagLayouts& PropertyBags() noexcept {
        return propertyBags_;
    }

    // 이 TypeRegistry 위의 임시 ObjectRegistry에 스크립트 runtime을 묶는 binder를 건다
    // (TemporaryRegistryBinder.h). 하나만 걸 수 있고 null이면 뗀다. binder는 뗄 때까지 산다.
    // 오류: 다른 스레드 WrongThread, 이미 걸려 있음 AlreadyExists.
    //
    // 사용 예:
    //   if (auto set = types.SetTemporaryRegistryBinder(&binder); !set) { return set; }
    Result<void> SetTemporaryRegistryBinder(const TemporaryRegistryBinder* binder) noexcept;

    // 걸린 binder다(없으면 null). 어느 스레드에서나 부른다.
    const TemporaryRegistryBinder* GetTemporaryRegistryBinder() const noexcept;

private:
    // Unregister·RevertRevision의 한 번 시도다(Busy면 바깥이 묶음 배치를 거두고 다시 부른다).
    Result<void> UnregisterOnce(TypeRegistrationToken token) noexcept;
    Result<TypeRegistrationToken> RevertRevisionOnce(TypeRegistrationToken current,
                                                     const TypeLease& previous) noexcept;
    // lease 0인 묶음 배치를 거둔다(거둔 것이 있으면 참 — 소유 스레드).
    Result<bool> CollectIdleBagLayouts() noexcept;

    friend class TypeLease;
    friend class StructView;
    friend class PropertyBagLayouts;
    struct Record;
    struct IndexGrowth;

    // Enum·Struct 레코드의 native 키 색인 키다(종류마다 native 키가 유일하다 — 클래스는 같은 native
    // 타입의 별칭 ID를 허용하므로 넣지 않는다).
    struct NativeIndexKey {
        const void* nativeType = nullptr;
        TypeKind kind = TypeKind::Struct;

        bool operator==(const NativeIndexKey&) const noexcept = default;
    };

    struct NativeIndexKeyHash {
        uint64 operator()(const NativeIndexKey& key) const noexcept {
            return HashCombine(MixHash(reinterpret_cast<uptr>(key.nativeType)),
                               static_cast<uint64>(key.kind));
        }
    };

    // 타입 도구 이름 색인의 해시·같음이다(ASCII 대소문자 무시 — 키는 레코드가 소유한 이름의
    // view다).
    struct ToolNameHash {
        uint64 operator()(StringView name) const noexcept;
    };

    struct ToolNameEqual {
        bool operator()(StringView left, StringView right) const noexcept;
    };

    using IdIndex = HashMap<TypeId, Record*>;
    using NativeIndex = HashMap<NativeIndexKey, Record*, NativeIndexKeyHash>;
    using ToolNameIndex = HashMap<StringView, Record*, ToolNameHash, ToolNameEqual>;

    // Register·RegisterRevision의 본문이다(replacing이 있으면 그 현재 revision을 대신한다 — TR-D2).
    Result<TypeRegistrationToken> RegisterClass(const TypeSchema&, RuntimeTypeOps,
                                                const TypeRegistrationToken* replacing) noexcept;
    // RegisterStruct·RegisterEnum과 그 RegisterRevision의 본문이다(TR-D2 개정 5).
    Result<TypeRegistrationToken>
    RegisterStructRecord(const TypeSchema&, RuntimeStructOps,
                         const TypeRegistrationToken* replacing) noexcept;
    Result<TypeRegistrationToken>
    RegisterEnumRecord(const EnumSchema&, RuntimeEnumOps,
                       const TypeRegistrationToken* replacing) noexcept;
    // 잠금 보유: replacing이 가리키는 현재 레코드다(token이 맞지 않으면 StaleHandle, 종류가
    // 다르면 Unsupported).
    Result<Record*> FindReplacedLocked(const TypeRegistrationToken& replacing,
                                       TypeKind kind) const noexcept;
    // 잠금 보유: 옛 revision을 색인(ID·도구 이름·native 키)에서 떼고 retired로 두며 새 레코드의
    // revision 번호를 정한다(새 레코드의 게시 — PublishLocked — 와 같은 잠금 안에서 부른다).
    void RetireLocked(Record* replaced, Record* record) noexcept;

    // 숨김 묶음 struct(TypeFlags::PropertyBag) 레코드를 연다 — 배치 표 전용(SRD13). 묶음 struct가
    // 아니면 NotFound다.
    Result<TypeLease> AcquirePropertyBagStruct(TypeId type) noexcept;

    // 잠금 보유: 레코드 하나에 lease를 더해 돌려준다(계수 포화는 Overflow).
    Result<TypeLease> LeaseLocked(Record*) noexcept;
    // 잠금 보유: FindFunction·FindFunctionByName의 본문이다(match가 참인 첫 함수 — 정의는
    // FunctionCall.cpp, 조회 순서는 FindFunction 설명).
    template <class Match>
    Result<FunctionHandle> FindFunctionLocked(TypeId type, Match match) noexcept;
    // 잠금 보유: ID·native 키 색인 조회다(없으면 nullptr).
    Record* FindLocked(TypeId) const noexcept;
    // 잠금 보유: 다른 형식이 참조로 쓸 수 있는 레코드 조회다(숨김 묶음 struct — TypeFlags::
    // PropertyBag — 는 nullptr). 등록의 참조 해석·Acquire 계열이 쓴다(ID 겹침 검사는 FindLocked).
    Record* FindVisibleLocked(TypeId) const noexcept;
    Record* FindNativeLocked(const void* nativeType, TypeKind kind) const noexcept;
    // 잠금 보유: 타입 도구 이름 색인 조회다(빈 이름·없으면 nullptr).
    Record* FindToolNameLocked(Span<const char> toolName) const noexcept;
    // mutating_ 아래 잠금 밖: 레코드 하나를 색인에 무할당으로 넣을 수 있게 준비한다(공간이
    // 모자라거나 지운 칸이 있는 색인은 새 색인을 할당해 둔다). 할당 실패는 그 오류이고 색인은
    // 그대로다. native가 참이면 native 키 색인도, toolName이 참이면 도구 이름 색인도 준비한다.
    Result<void> PrepareIndexes(IndexGrowth&, bool native, bool toolName = false) noexcept;
    // 잠금 보유: record를 목록 머리와 색인에 게시한다(무할당 — 새 색인이 있으면 내용을 옮겨 바꾸고
    // 옛 색인은 growth로 넘겨 잠금 밖에서 반환한다). 도구 이름이 있는 레코드는 도구 이름 색인에도
    // 넣는다(PrepareIndexes의 toolName으로 준비해 둔다).
    void PublishLocked(Record* record, IndexGrowth&) noexcept;
    // 잠금 보유: record를 색인에만 넣는다(PublishLocked의 색인 부분 — 목록에 이미 있는 retired
    // 레코드를 되살릴 때, RevertRevision).
    void IndexLocked(Record* record, IndexGrowth&) noexcept;
    Result<TypeLease> Clone(void*) noexcept;
    void Release(void*) noexcept;
    // TypeLease::IsCurrent의 본문이다(retired 표지는 잠금 안에서 바뀐다).
    bool IsCurrentRecord(const void*) const noexcept;
    // token이 가리킨 레코드(generation으로 가린다)가 현재이거나 retired로 아직 목록에 있는지다
    // (PropertyBagLayouts가 옛 revision 배치를 뺄 때를 정한다 — 리플렉션 B9n4c. 같은
    // TypeId·revision 번호의 다른 레코드와 섞지 않는다).
    bool HoldsRecord(TypeRegistrationToken token) const noexcept;
    void DestroyRecord(Record*) noexcept;
    // gate_를 쥔 채 부른다. fields의 대상 형식(FieldTargetType — 배열이면 원소)이 Enum·Struct인
    // 필드가 가리키는 레코드를 찾아 종류·native 키(thunkType)·의존 계수 여유를 확인하고, targets가
    // 있으면 필드별 대상(그 밖은 nullptr)을 쓴다. ownerWorldOnly가 거짓이면 WorldOnly 소유자를
    // 요구하는 struct(원소 포함)를 거부하고, 참조 struct 원소 배열(StructRefArray)의 원소가
    // Registry 컨테이너를 담으면 거부한다(InvalidArgument). Optional 내부·Map 값·Set 원소의
    // struct는 값 struct여야 한다(InvalidArgument). Map 키가 Enum이면 그 레코드도 같은
    // 규칙(종류·native 키 — thunkType(..., key = true))으로 찾아 keyTargets(있으면)에 쓴다(리플렉션
    // B9f2). self는 struct 등록이 자기 ID를 준다(ExternalFieldStorage XF-D27): 대상이 self인
    // 원소 배열·Optional·Map 값 필드는 찾지 않고 native 키를 selfNative와 대조한다(targets는 null —
    // 등록이 레코드를 만든 뒤 채운다). 그 밖 자리의 self 대상은 InvalidArgument다.
    Result<void> ResolveValueTypes(Span<const FieldSchema> fields,
                                   const void* (*thunkType)(const void* context, Guid fieldId,
                                                            bool key),
                                   const void* context, bool ownerWorldOnly, Record** targets,
                                   Record** keyTargets, TypeId self = TypeId{},
                                   const void* selfNative = nullptr) noexcept;

    Allocator& allocator_;
    mutable platform::Mutex gate_;
    // 클래스 기본값 생성 잠금이다(gate_와 다르다 — 생성 중 ClassRef 판정이 gate_를 잡는다. 순서는
    // defaultsGate_ → gate_ 한 방향). 잠금 안에서 생성자(사용자 코드)가 돈다.
    mutable platform::Mutex defaultsGate_;
    // 지금 기본값을 만드는 스레드다(0 = 없음 — 같은 스레드의 재진입을 Fatal로 잡는다).
    uint64 defaultsBuilder_ = 0;
    // 등록 레코드의 이중 연결 목록이다(머리가 가장 최근 등록 — Shutdown이 이 순서로 의존자부터
    // 파괴한다).
    Record* records_ = nullptr;
    // TypeId → 레코드(모든 종류), (native 키, 종류) → 레코드(Enum·Struct), 타입 도구 이름 →
    // 레코드(도구 이름이 있는 클래스·struct) 색인이다. 조회는 잠금 안이고, 할당은 mutating_ 아래
    // 잠금 밖에서 새 색인으로 한다(잠금 안 삽입·삭제는 무할당 — 할당기 콜백을 잠금 안에서 부르지
    // 않는다). 삭제가 남긴 칸이 있으면 다음 등록이 새 색인으로 정리한다.
    IdIndex byId_;
    NativeIndex byNative_;
    ToolNameIndex byToolName_;
    // 임시 Registry를 묶는 binder다(gate_ — 소유하지 않는다).
    const TemporaryRegistryBinder* temporaryBinder_ = nullptr;
    bool idErased_ = false;
    bool nativeErased_ = false;
    bool toolNameErased_ = false;
    uint64 domain_ = 0;
    uint64 ownerThread_ = 0;
    uint32 nextGeneration_ = 1;
    bool closed_ = false;
    bool mutating_ = false;
    // 묶음 배치 표다(색인·잠금 뒤에 선언 — 소멸은 그 앞이다).
    PropertyBagLayouts propertyBags_;
};

} // namespace rocks
