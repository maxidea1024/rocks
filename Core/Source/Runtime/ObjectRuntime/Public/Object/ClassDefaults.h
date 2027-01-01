#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Error.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

// 클래스 기본값 레코드다(Docs/Design/RuntimeClassMetadata.ko.md '클래스 기본값 구현 명세 — A5a
// 레코드'). 타입 등록 세대 하나에 붙는 불변 값 블록이며 객체가 아니다(UE CDO 대응 — 살아 있는 기본
// 객체를 두지 않는다). 만드는 쪽은 ObjectSerialization `AcquireClassDefaults`이고 이 헤더는 자료와
// 등록 레코드 슬롯의 계약만 둔다.
namespace rocks {

class TypeLease;
class TypeRegistry;

// 레코드 구성이다. 값은 지문의 구성 byte이며 구성이 늘면 다음 번호를 주고 번호를 다시 쓰지 않는다.
// Editor는 저장 정책 제외 {Transient}, Cooked는 {Transient, EditorOnly}다.
enum class ClassDefaultsConfiguration : uint8 {
    Editor = 0,
    Cooked = 1,
};

// 레코드를 만들지 못한 이유다.
enum class ClassDefaultsReason : uint8 {
    None,
    // 추상 타입(construct 없음) — 기본값 조회가 Unsupported다.
    Abstract,
    // completeFieldLayout이 거짓인 타입이다. 손 함수표는 저장 자체가 Unsupported이고, native 파생
    // (ancestorFieldLayout)은 레코드 없이 조상 필드를 전부 저장한다.
    IncompleteLayout,
    // base 사슬에 생성 코덱 표지(RuntimeTypeOps::generatedFieldCodecs)가 없는 레코드가 있다(손
    // 함수표 — 레코드 없이 전부 저장한다).
    ManualFields,
    // 생성자를 두 번 실행한 인코딩이 다르다(생성자 결정성 계약 위반 — fieldPath 첫 단계가 첫 다른
    // 필드).
    NonDeterministic,
    // 기본값에 non-null 객체 참조(강한·weak)가 있다(World 객체 참조는 기본값이 될 수 없다 —
    // fieldPath). Soft 참조는 클래스 레코드와 선언 subobject 레코드가 받는다
    // (ClassDefaults::SoftReferences — Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.27절 c-D3).
    // 값 경로가 MaxPropertyPathSteps보다 깊은 Soft 참조도 이 이유다.
    NonNullReference,
    // 그 밖의 codec 오류(error에 원본 오류 코드).
    EncodeFailed,
    // 객체 밖 필드의 host가 클래스 초기값(원본 모드 load)을 주지 못한다 — 초기값이 상수식이 아닌
    // 스크립트 필드(Docs/Design/ExternalFieldStorage.ko.md XF-D10 — fieldPath가 그 필드). 레코드
    // 없는 정상 타입이다(전부 저장).
    ExternalDefaults,
    // 선언 subobject 기본값 hook이 기록 모드(Registry 밖 임시 인스턴스 — Transaction() null)에서
    // 값을 쓰지 못한다(hook이 Unsupported — 예: Sparks 필드 인자를 가진 소유 component,
    // Docs/Design/ ScriptRuntime/28-EI6-Plan.ko.md 32.57절 c5b3-D4). 선언 subobject 레코드 없는
    // 정상 소유 클래스다(subobject는 전부 저장 — type은 소유 클래스).
    SubobjectHookUnsupported,
};

// 레코드 진단이다. 복사할 수 있는 고정 크기 값이라 실패 기억과 함께 등록 레코드에 남는다.
// fieldPath는 그 타입 스키마 기준의 경로 단계다(Map key 단계는 key 값 없이 단계만 —
// FormatPropertyPath로 텍스트를 만들 때 key 단계는 쓰지 못한다).
struct ClassDefaultsDiagnostic {
    ClassDefaultsReason reason = ClassDefaultsReason::None;
    ErrorCode error = ErrorCode::None;
    TypeId type{};
    PathStep fieldPath[MaxPropertyPathSteps]{};
    usize fieldPathSteps = 0;

    Span<const PathStep> FieldPath() const noexcept {
        return Span<const PathStep>(fieldPath, fieldPathSteps);
    }

    void SetFieldPath(Span<const PathStep> steps) noexcept {
        fieldPathSteps = steps.Size() < MaxPropertyPathSteps ? steps.Size() : MaxPropertyPathSteps;
        for (usize index = 0; index < fieldPathSteps; ++index) {
            fieldPath[index] = steps[index];
        }
    }
};

// 레코드가 담은 non-null Soft 참조 하나다(Docs/Design/RuntimeClassMetadata.ko.md '참조 기본값과
// 의존', ScriptRuntime 29.27절 c-D3). 로드 대조가 파일에 없는(기준) 값의 의존을 채우는 데 쓴다:
// asset은 대상, effectiveFlags는 그 위치의 유효 플래그(EditorOnly·Required — PropagateFieldFlags),
// fieldIds는 값 경로 단계마다의 필드 ID다(원소·key 단계도 그 컨테이너 필드 ID — 차이 형식 로드의
// present 경로와 같은 사슬로 덮임을 판정한다).
struct ClassDefaultsSoftReference {
    AssetId asset{};
    uint32 effectiveFlags = 0;
    uint32 stepCount = 0;
    Guid fieldIds[MaxPropertyPathSteps]{};

    Span<const Guid> FieldIds() const noexcept {
        return Span<const Guid>(fieldIds, stepCount);
    }
};

// 게시된 레코드다(불변 — TypeRegistry allocator의 한 블록, 등록 레코드가 해제한다). byte는 그래프
// 저장과 같은 wire의 클래스 Record다(머리에 schema id·version).
class ClassDefaults {
public:
    Span<const uint8> Record(ClassDefaultsConfiguration configuration) const noexcept {
        return configuration == ClassDefaultsConfiguration::Editor ? editor_ : cooked_;
    }

    // 그 구성 레코드의 지문이다(레코드 byte·구성·그래프 형식 버전의 ContentHash). 레코드 header가
    // 만든 형의 TypeId를 담으므로 선언 subobject 표 항목 형을 SubobjectClass로 바꾸면 지문도 바뀐다
    // (Docs/Design/Prefab 16.40절 SC7).
    const ContentHash& Fingerprint(ClassDefaultsConfiguration configuration) const noexcept {
        return configuration == ClassDefaultsConfiguration::Editor ? editorFingerprint_
                                                                   : cookedFingerprint_;
    }

    // 그 구성 레코드의 non-null Soft 참조다(값 경로 순 — encode 순서). 없으면 비어 있다.
    Span<const ClassDefaultsSoftReference>
    SoftReferences(ClassDefaultsConfiguration configuration) const noexcept {
        return configuration == ClassDefaultsConfiguration::Editor ? editorSoft_ : cookedSoft_;
    }

private:
    friend class TypeLease;

    Span<const uint8> editor_{};
    Span<const uint8> cooked_{};
    Span<const ClassDefaultsSoftReference> editorSoft_{};
    Span<const ClassDefaultsSoftReference> cookedSoft_{};
    ContentHash editorFingerprint_{};
    ContentHash cookedFingerprint_{};
};

// 만드는 쪽(builder)이 채우는 초안이다. byte는 builder의 작업 allocator에 있고 게시가 TypeRegistry
// allocator로 복사한다.
struct ClassDefaultsDraft {
    Span<const uint8> editorRecord{};
    Span<const uint8> cookedRecord{};
    ContentHash editorFingerprint{};
    ContentHash cookedFingerprint{};
    // 레코드의 non-null Soft 참조다(값 경로 순).
    Span<const ClassDefaultsSoftReference> editorSoftReferences{};
    Span<const ClassDefaultsSoftReference> cookedSoftReferences{};
};

// 생성 잠금 안에서 부르는 builder다. 성공이면 draft를 채운다. 실패면 그 오류를 돌려주고
// diagnostic에 이유를 둔다(기억 여부는 IsRememberedClassDefaultsFailure). types는 그 lease의
// TypeRegistry다 (ClassRef 판정 — 잠금 보호 Acquire). user는 호출자 문맥이다.
using ClassDefaultsBuilder = Result<void> (*)(void* user, const TypeLease& lease,
                                              TypeRegistry& types, ClassDefaultsDraft& draft,
                                              ClassDefaultsDiagnostic& diagnostic) noexcept;

// 소유 클래스의 선언 subobject 기본값 레코드를 만드는 함수다(Docs/Design/Prefab 10.6절 —
// TypeLease::ResolveSubobjectDefaults가 부른다). lease는 소유 클래스, drafts는 펼친 subobject 표와
// 같은 수·순서의 초안이다(초안 byte는 user가 가진 저장소를 빌리고 게시가 복사한다).
using SubobjectDefaultsBuilder = Result<void> (*)(void* user, const TypeLease& lease,
                                                  TypeRegistry& types,
                                                  Span<ClassDefaultsDraft> drafts,
                                                  ClassDefaultsDiagnostic& diagnostic) noexcept;

// 이유의 영어 이름이다(진단·경고 출력 — "None"·"Abstract"·…·"EncodeFailed").
constexpr const char* ClassDefaultsReasonName(ClassDefaultsReason reason) noexcept {
    switch (reason) {
    case ClassDefaultsReason::None:
        return "None";
    case ClassDefaultsReason::Abstract:
        return "Abstract";
    case ClassDefaultsReason::IncompleteLayout:
        return "IncompleteLayout";
    case ClassDefaultsReason::ManualFields:
        return "ManualFields";
    case ClassDefaultsReason::NonDeterministic:
        return "NonDeterministic";
    case ClassDefaultsReason::NonNullReference:
        return "NonNullReference";
    case ClassDefaultsReason::EncodeFailed:
        return "EncodeFailed";
    case ClassDefaultsReason::ExternalDefaults:
        return "ExternalDefaults";
    case ClassDefaultsReason::SubobjectHookUnsupported:
        return "SubobjectHookUnsupported";
    }

    return "Unknown";
}

// 레코드 없는 타입의 이유인지다(RuntimeClassMetadata 'A5c 지문 연결' 레코드 유무 분류): 추상·불완전
// 레이아웃·손 함수표·객체 밖 필드 초기값 없음·기록 모드를 못 쓰는 subobject hook은 정상적으로
// 레코드가 없다(차이 저장은 전부 저장, 지문 없음). 그 밖의 이유는 레코드 실패(타입 계약 위반)다.
constexpr bool IsClassWithoutDefaults(ClassDefaultsReason reason) noexcept {
    return reason == ClassDefaultsReason::Abstract ||
           reason == ClassDefaultsReason::IncompleteLayout ||
           reason == ClassDefaultsReason::ManualFields ||
           reason == ClassDefaultsReason::ExternalDefaults ||
           reason == ClassDefaultsReason::SubobjectHookUnsupported;
}

// 등록 세대 동안 기억하는 실패인지다: 결정적 이유(같은 타입이면 늘 같은 실패)만 기억한다. 일시
// 오류(OutOfMemory·Busy·ShuttingDown·NotFound — ClassRef 대상이 아직 등록 전·접근 오류)는 기억하지
// 않아 다음 호출이 다시 만든다.
constexpr bool
IsRememberedClassDefaultsFailure(const ClassDefaultsDiagnostic& diagnostic) noexcept {
    switch (diagnostic.error) {
    case ErrorCode::OutOfMemory:
    case ErrorCode::Busy:
    case ErrorCode::ShuttingDown:
    case ErrorCode::NotFound:
    case ErrorCode::WrongThread:
    case ErrorCode::WrongContext:
        return false;
    default:
        break;
    }

    return diagnostic.reason != ClassDefaultsReason::None;
}

} // namespace rocks
