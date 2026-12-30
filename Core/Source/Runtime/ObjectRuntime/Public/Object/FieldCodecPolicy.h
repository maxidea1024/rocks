#pragma once

#include <Object/AssetId.h>
#include <Object/ConstructionContext.h>
#include <Object/FieldCodecHooks.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/StructRefArray.h>
#include <Object/TypeLease.h>
#include <Platform/Fatal.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <Serialization/RecordList.h>
#include <Serialization/ValueArray.h>

// 필드 codec 문맥 사슬의 첫 조각으로 저장·복원 정책과 위치·참조 형식이다(Docs/Design/
// ReflectionFoundations.ko.md 6.1–6.4절). 정책 enum(UndeclaredEnumPolicy·NewerVersionPolicy·
// UnknownClassPolicy·UnknownFieldPolicy), 저장·복원 정책(FieldEncodePolicy·FieldDecodePolicy),
// 위치 프레임(FieldCodecFrame), 참조 기대 형식(ReferenceExpectation)과 읽은 강한 참조
// (DecodedReference)가 있다. 사슬(FieldCodecPolicy → FieldCodecContext → FieldEncodeContext →
// FieldCodec)은 각 조각이 앞 조각을 include하므로 직접 include하지 말고 Object/FieldCodec.h로
// 받는다.
namespace rocks {

class NamePool;

// 미선언 enum 값을 읽었을 때: 거부(InvalidArgument) 또는 진단 후 대체 값(EnumReplacementValue).
enum class UndeclaredEnumPolicy : uint8 {
    Reject,
    ReportAndDefault
};

// 저장 버전이 현재 스키마보다 높을 때: 거부 또는 아는 필드만 읽고 진단(읽기 전용 열기 — A1).
enum class NewerVersionPolicy : uint8 {
    Reject,
    LoadNewerSkippingUnknown
};

// 등록되지 않은 클래스를 가리키는 ClassRef 값(ValueKind::ClassReference)을 읽었을 때: 거부(기본,
// NotFound) 또는 진단(UnknownClassReference) 후 null(Docs/Design/ReflectionExtensions.ko.md 5.2절 —
// 클래스를 지운 패키지를 열어 고칠 때 쓴다). 등록은 됐지만 클래스가 아니거나 Base의 파생이 아닌
// 값은 정책과 무관하게 InvalidArgument다. Map 키·Set 원소 자리에는 값을 바꾸는 정책을 쓰지
// 않는다(늘 NotFound — 같은 문서 1.7절, 리플렉션 B9f2). 미선언 enum 정책(UndeclaredEnumPolicy)도 키
// 자리에서는 늘 거부다(InvalidArgument).
enum class UnknownClassPolicy : uint8 {
    Reject,
    ReportAndNull
};

// 등록되지 않은 struct를 담은 InstancedStruct 값(ValueKind::InstancedStruct — 리플렉션 B9j)이나
// 서술이 가리키는 enum·struct·클래스가 등록되지 않은 PropertyBag 값(ValueKind::PropertyBag —
// 리플렉션 B9n, 28.3절)을 읽었을 때: 거부(기본, NotFound) 또는 진단(UnknownStructType) 후
// 비움(Docs/Design/ReflectionExtensions.ko.md 11절 — struct를 지운 데이터를 열어 고칠 때 쓴다,
// UE는 경고 뒤 비운다).
// 등록은 됐지만 struct가 아니거나(클래스·enum) 담을 수 없는 struct·깊이 합 위반은 정책과 무관하게
// InvalidArgument다.
enum class UnknownStructTypePolicy : uint8 {
    Reject,
    ReportAndClear
};

// 스키마에 없는 필드: 진단 후 건너뛰기(기본) 또는 거부(쿠킹 데이터는 정확히 일치해야 한다).
enum class UnknownFieldPolicy : uint8 {
    SkipAndReport,
    Reject
};

// 스키마에 있는 필드의 저장 wire가 지금 필드의 wire와 다를 때(필드 형을 바꿨다 — 예: Sparks
// `var Seeded: int` → `float`, 같은 FieldId): 거부(기본, TypeMismatch) 또는 진단(RetypedField) 후
// 건너뛰기(값은 지금 값 — 에디터 열기가 읽기 전용으로 연다, Docs/Design/ScriptRuntime/
// 39-EI6f3c.ko.md 32.131절). 건너뛰기는 진단을 받을 곳(hooks)이 있어야 한다. wire가 같은 형
// 바꿈(int ↔ enum, struct A ↔ B)은 이 정책 밖이다.
enum class RetypedFieldPolicy : uint8 {
    Reject,
    SkipAndReport
};

// 저장된 필드·struct 멤버가 지금은 Transient일 때(저장한 뒤 저장 표시를 뺐다): 거부(기본,
// Unsupported — Transient 이벤트는 CorruptData) 또는 진단(UnknownField — 이제 저장하지 않는
// 필드라 지운 필드와 같다) 후 건너뛰기(값은 지금 값). 세이브 게임이 쓴다(Docs/Design/
// SaveGame.ko.md 5절). 건너뛰기는 진단을 받을 곳(hooks)이 있어야 한다.
enum class TransientFieldPolicy : uint8 {
    Reject,
    SkipAndReport
};

// Reject가 거부한 첫 형이 바뀐 저장 필드다(FieldDecodePolicy::rejectedRetype — Docs/Design/
// ScriptRuntime/39-EI6f3c.ko.md 32.131절 c2-D9). 실패한 로드가 hooks 없이도 원인(어느 형의 어느
// 필드)을 로그에 남기게 한다. value는 다른 저장 tag(컨테이너면 안쪽 tag)다.
struct RetypedFieldNote {
    TypeId objectType{};
    Guid field{};
    uint32 storedWire = 0;
    bool found = false;
};

// 저장 정책이다. rejectMissingRequired는 패키지 저장·쿠킹이 켜며 Required 참조가 null이면
// InvalidArgument다. excludedFlags의 비트(예: 쿠킹의 EditorOnly, 에셋 복제의 DuplicateTransient |
// NonTryoutDuplicateTransient)를 유효 플래그에 가진 필드는 저장하지 않는다(Transient는 항상 제외).
// includeFlags(0이면 끔 — 리플렉션 B9h1)가 0이 아니면 필드·struct 멤버마다 자기 플래그(전파하지
// 않는다 — UE처럼 멤버마다 표시)에 그 비트가 없으면 쓰지 않는다(세이브게임 = SaveGame). Atomic
// struct 안의 멤버에는 적용하지 않는다(통째 단위).
//
// 사용 예(세이브게임 저장):
//   ObjectGraphSaveOptions options;
//   options.policy.includeFlags = static_cast<uint32>(FieldFlags::SaveGame);
struct FieldEncodePolicy {
    bool rejectMissingRequired = false;
    uint32 excludedFlags = 0;
    uint32 includeFlags = 0;
};

// 복원 정책이다. 기본은 미선언 enum·높은 버전 거부, 모르는 필드는 진단 후 건너뛰기다. Record에 없는
// 영속 필드·struct 멤버는 정책이 아니라 형식 규칙으로 기준 값(생성 직후 값)을 유지한다(누락 = 기준
// — Docs/Design/ObjectFoundations.ko.md 4절). excludedFlags는 이 데이터에 없어야 하는 유효 플래그다
// (저장의 FieldEncodePolicy::excludedFlags와 짝 — 쿠킹 로드 = EditorOnly): 그런 필드·멤버(배열이면
// 그 원소 포함)가 있으면 InvalidArgument이고, 없으면 기준 값이며 Required 실효 값 검사에서도 뺀다.
//
// 사용 예(쿠킹 데이터 로드):
//   ObjectGraphLoadOptions options;
//   options.policy.unknownField = UnknownFieldPolicy::Reject;
//   options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
struct FieldDecodePolicy {
    UndeclaredEnumPolicy undeclaredEnum = UndeclaredEnumPolicy::Reject;
    NewerVersionPolicy newerVersion = NewerVersionPolicy::Reject;
    UnknownFieldPolicy unknownField = UnknownFieldPolicy::SkipAndReport;
    // 형이 바뀐 저장 필드 정책이다(위 RetypedFieldPolicy).
    RetypedFieldPolicy retypedField = RetypedFieldPolicy::Reject;
    // null이 아니면 Reject가 거부한 첫 형이 바뀐 필드를 받는다(위 RetypedFieldNote — 로드 동안 살아
    // 있어야 한다). 진단(hooks)과 따로 늘 채운다 — hooks 유무가 바꾸는 로드 동작을 건드리지 않는다.
    RetypedFieldNote* rejectedRetype = nullptr;
    // 저장된 필드가 지금은 Transient일 때의 정책이다(위 TransientFieldPolicy).
    TransientFieldPolicy transientField = TransientFieldPolicy::Reject;
    uint32 excludedFlags = 0;
    UnknownClassPolicy unknownClass = UnknownClassPolicy::Reject;
    // 포함 필터다(0이면 끔 — 리플렉션 B9h1, 저장의 includeFlags와 짝): 0이 아니면 자기 플래그에 이
    // 비트가 없는 필드·struct 멤버(Atomic struct 안의 멤버 제외)가 파일에 있으면
    // InvalidArgument이고, Required 실효 값 검사에서도 뺀다.
    uint32 includeFlags = 0;
    // InstancedStruct 값의 미등록 struct·PropertyBag 값의 미등록 서술 대상 정책이다(리플렉션
    // B9j·B9n).
    UnknownStructTypePolicy unknownStructType = UnknownStructTypePolicy::Reject;
    // 건너뛰는 유효 플래그다(0이면 끔 — Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.3절): 이
    // 비트를 유효 플래그에 가진 필드·struct 멤버(배열·컨테이너면 원소 포함, 이벤트 필드면 바인딩
    // 기록)가 Record에 있으면 검증은 하고(byte 손상·한도·참조 범위) 적용하지 않는다 — 값은
    // 기준(생성 직후 값 + 앞 단계 적용)으로 남는다. 건너뛴 참조는 간선이 아니고(도달 검사·기대 형식
    // 검사·외부 참조 쓰임에 들지 않는다) Soft 수집·struct 관찰·present 판정도 하지 않으며 Required
    // 실효 값 검사에서도 뺀다. excludedFlags·includeFlags와 비트가 겹치면 복원 진입점이
    // InvalidArgument다(DecodeFlagsOverlap). 건너뛴 weak·외부 참조는 범위만 확인하고 기대 형식은
    // 확인하지 않는다. 건너뛰는 값은 2단계 몫 예산을 청구하지 않는다.
    //
    // 그래프 복원(LoadObjectGraph·단계형 복원·LoadStructRecord) 전용이다 — 패키지 로드는 자기
    // 정책을 만들어 이 값을 쓰지 않는다(건너뛴 참조는 외부 참조 쓰임에 들지 않아 import 대조와 맞지
    // 않는다).
    //
    // 사용 예(프리팹 spawn — 복제 제외 필드는 원형 값을 쓰지 않는다):
    //   options.policy.skippedFlags = static_cast<uint32>(FieldFlags::DuplicateTransient) |
    //                                 static_cast<uint32>(FieldFlags::NonTryoutDuplicateTransient);
    uint32 skippedFlags = 0;
};

// policy의 skippedFlags가 excludedFlags·includeFlags와 비트가 겹치는지다(겹치면 뜻이 다르므로 복원
// 진입점이 InvalidArgument로 거부한다 — 우선순위를 정하지 않는다).
constexpr bool DecodeFlagsOverlap(const FieldDecodePolicy& policy) noexcept {
    return (policy.skippedFlags & (policy.excludedFlags | policy.includeFlags)) != 0;
}

class RecordScope;

// 지금 처리하는 필드 위치 하나다. field는 그 필드(struct 멤버면 멤버), declaringType은 그 필드를
// 선언한 클래스·struct, effectiveFlags는 PropagateFieldFlags로 전파된 플래그(배열 원소와 원소
// struct 멤버는 배열 필드의 것을 공유·전파한다), enumeration은 Enum 필드·enum 원소 배열(Map의 값·
// Set의 원소 포함)의 등록된 enum 스키마(그 밖은 nullptr), structure는 Struct 필드·struct 원소
// 배열(Map의 값 struct 포함)의 등록 struct(그 밖은 빈 view), index는 배열·Map·Set 필드에서 지금
// 처리하는 원소의 삽입 순번(아니면 NoIndex — 원소마다 새 프레임을 만들지 않고 ElementIndexScope가
// 이 칸을 쓴다, 진단 경로는 [배열[i], 멤버] — Map 항목·Set 원소도 키를 복사하지 않고 순번으로
// 표기한다, Docs/Design/ReflectionExtensions.ko.md 1.6절), keyEnumeration은 키가 Enum인 Map 필드의
// 키 enum 스키마(리플렉션 B9f2 — TypeLease::FieldKeyEnum, 그 밖은 nullptr)다.
struct FieldCodecFrame {
    static constexpr uint32 NoIndex = NumericLimits<uint32>::Max();

    const FieldSchema* field = nullptr;
    TypeId declaringType{};
    uint32 effectiveFlags = 0;
    const EnumSchema* enumeration = nullptr;
    StructView structure{};
    uint32 index = NoIndex;
    const FieldCodecFrame* parent = nullptr;
    const EnumSchema* keyEnumeration = nullptr;
};

// 참조(강한·weak)의 기대 형식이다. schemaType은 스키마의 기대 타입(0 = Object), staticNative는
// 생성 thunk의 정적 대상 타입 NativeTypeKey<T>()(Object거나 모르면 nullptr)다. 대상은 둘 다를 상속
// 규칙으로 만족해야 한다.
struct ReferenceExpectation {
    TypeId schemaType{};
    const void* staticNative = nullptr;
};

// 읽은 강한 참조다. 1단계는 isNull만 정확하고 handle은 비어 있다. 2단계는 만든 객체 handle이다.
struct DecodedReference {
    bool isNull = true;
    ObjectHandle handle{};
};

} // namespace rocks
