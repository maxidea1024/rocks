#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Base/NumericLimits.h>
#include <Core/Math/DisplayUnit.h>

// 리플렉션 편집 메타데이터 블록이다(Docs/Design/EditorMetadata 1장 — UiToolkit CU1, UE
// WITH_METADATA). Inspector·프로젝트 설정·선택 목록이 필드·타입·enum을 어떻게 보이고 편집하는지
// 정한다. FieldSchema·TypeSchema·EnumSchema가 블록 포인터 하나(editor)를 가지며,
// ROCKS_WITH_EDITOR_DATA=0 빌드에서는 생성 코드가 블록을 만들지 않아 null이다. 소비처는 null을
// "편집 메타 없음"으로 읽는다. 블록은 등록이 깊게 복사하고 형식·의미를 검사한다(1.1절).
namespace rocks {

// 필드 노출이다(EditorMetadata 2.1절 — UE EditAnywhere·VisibleAnywhere).
enum class EditExposure : uint8 {
    None,
    Edit,
    DisplayOnly,
};

// 편집 위치다(UiToolkit 7.3 (a) — 원형·배치 인스턴스, UE *DefaultsOnly·*InstanceOnly).
enum class EditScope : uint8 {
    Any,
    Archetype,
    Instance,
};

// 값 없는 필드 지정자다(EditorMetadata 2장 — 이름은 지정자와 같다).
enum class FieldEditFlags : uint32 {
    None = 0,
    Advanced = 1u << 0,
    InlineToggle = 1u << 1,
    NoInlineToggle = 1u << 2,
    MultiLine = 1u << 3,
    FixedUnits = 1u << 4,
    NoClear = 1u << 5,
    AllowAbstract = 1u << 6,
    FixedSize = 1u << 7,
    FixedOrder = 1u << 8,
    NoDuplicate = 1u << 9,
    FlattenStruct = 1u << 10,
    NoAlpha = 1u << 11,
    NoReset = 1u << 12,
    RebuildOnChange = 1u << 13,
    ExclusiveMin = 1u << 14,
    ExclusiveMax = 1u << 15,
    Instanced = 1u << 16,
};

// 알려진 FieldEditFlags 비트 전체다(등록이 모르는 비트를 거부한다).
inline constexpr uint32 KnownFieldEditFlags = (1u << 17) - 1;

constexpr bool HasFlag(uint32 flags, FieldEditFlags flag) noexcept {
    return (flags & static_cast<uint32>(flag)) != 0;
}

// 값 없는 타입 지정자다(EditorMetadata 2.9절 — UiToolkit 7.3 (e)).
enum class TypeEditFlags : uint32 {
    None = 0,
    HiddenInPicker = 1u << 0,
    NotPlaceable = 1u << 1,
    CollapseCategories = 1u << 2,
};

inline constexpr uint32 KnownTypeEditFlags = (1u << 3) - 1;

constexpr bool HasFlag(uint32 flags, TypeEditFlags flag) noexcept {
    return (flags & static_cast<uint32>(flag)) != 0;
}

// 숫자 한정자 값이다(EditorMetadata 2.3절). 필드 값 형식에 맞는 종류만 쓴다: 부호 있는 정수 필드는
// Int, 부호 없는 정수 필드는 UInt, 실수 필드는 Float(Float32 필드는 생성 때 float로 반올림한 값).
// None이면 그 한정자가 없다.
struct EditNumber {
    enum class Kind : uint8 {
        None,
        Int,
        UInt,
        Float,
    };

    Kind kind = Kind::None;
    int64 integer = 0;
    uint64 unsignedValue = 0;
    double real = 0.0;
};

// 편집 조건 후위 연산이다(EditorMetadata 3.3절).
enum class EditConditionOpCode : uint8 {
    LoadField,
    CallFunction,
    PushBool,
    PushInt,
    PushUInt,
    PushFloat,
    PushEnum,
    PushNull,
    Equal,
    NotEqual,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    BitTest,
    Not,
    And,
    Or,
};

struct EditConditionOp {
    EditConditionOpCode code = EditConditionOpCode::PushBool;
    // LoadField의 필드 ID다(주인 스키마에서 찾는다).
    Guid field{};
    // CallFunction의 FunctionId다. staticCall이면 대상 없이 부른다.
    Guid function{};
    // CallFunction 조회를 시작할 타입 ID다(멤버 함수는 필드를 선언한 타입, static은 Type::의 Type —
    // TypeRegistry::FindFunction이 기반 사슬을 본다. EditorMetadata 3.3절).
    Guid functionType{};
    bool staticCall = false;
    // PushBool 값이다.
    bool boolean = false;
    // PushInt·PushUInt·PushFloat·PushEnum(Int — 열거자 값) 값이다.
    EditNumber number{};
};

// 편집 조건 하나다. ops가 비면 조건이 없다. text는 원문(진단·tooltip)이다.
struct EditConditionProgram {
    Span<const EditConditionOp> ops{};
    Span<const char> text{};
};

// 편집 조건 표 길이·원문 상한이다(EditorMetadata 3.3절).
inline constexpr usize MaxEditConditionOps = 64;
inline constexpr usize MaxEditConditionBytes = 256;

// 표시 문자열 한도다(EditorMetadata 1.2절, UiToolkit 7.3 (d)).
inline constexpr usize MaxDisplayNameBytes = 128;
inline constexpr usize MaxHelpBytes = 1024;
inline constexpr usize MaxCategoryDepth = 8;
inline constexpr usize MaxCategorySegmentBytes = 64;
inline constexpr usize MaxCategoryBytes = 256;
inline constexpr usize MaxElementTitleBytes = 256;
// 타입 범주 목록(';'로 이은 범주 경로 — 2.9절)의 전체 byte 상한이다.
inline constexpr usize MaxCategoryListBytes = 1024;
// AllowedTypes·ExcludedTypes 목록 하나의 타입 수 상한이다(2.6절).
inline constexpr usize MaxEditTypeFilters = 64;
// AllowedValues·ExcludedValues 목록 하나의 열거자 수 상한이다(2.11절).
inline constexpr usize MaxEditEnumFilters = 64;
// 타입 필드 숨김·여러 줄 목록(HideFields·MultiLineFields 병합 값 — 2.12절) 하나의 필드 수
// 상한이다.
inline constexpr usize MaxTypeFieldOverrides = 64;

// 필드 편집 메타다(EditorMetadata 1.1절·2장). 모든 view는 생성 코드의 정적 저장소이거나(등록 전)
// 레코드 블록(등록 뒤 — 등록이 깊게 복사한다)을 가리킨다.
struct FieldEditorMeta {
    EditExposure exposure = EditExposure::None;
    EditScope scope = EditScope::Any;
    // FieldEditFlags다.
    uint32 flags = 0;
    // 범주 경로("A|B" — UiToolkit 7.3 (d))다.
    Span<const char> category{};
    Span<const char> help{};
    EditNumber min{};
    EditNumber max{};
    EditNumber sliderMin{};
    EditNumber sliderMax{};
    EditNumber step{};
    // 0이면 지정하지 않은 것이다(1과 같다).
    double sliderExponent = 0.0;
    DisplayUnit units = DisplayUnit::None;
    EditConditionProgram enableIf{};
    EditConditionProgram showIf{};
    // 후보 함수(Options — 2.5절)의 FunctionId다. optionsStatic이면 static 함수다.
    Guid options{};
    // options 조회를 시작할 타입 ID다(멤버 함수는 필드를 선언한 타입, static은 Type::의 Type).
    Guid optionsType{};
    bool optionsStatic = false;
    Span<const Guid> allowedTypes{};
    Span<const Guid> excludedTypes{};
    Guid mustImplement{};
    // DisplayAfter 대상 필드 ID다(같은 타입 — 기반 포함).
    Guid displayAfter{};
    Span<const char> elementTitle{};
    // 에셋 bundle 이름 목록(ROCKS_PROPERTY(AssetBundles="a,b") — Docs/Design/AssetSystem 10.2절
    // A4e2a, UE meta=(AssetBundles=…))이다. 쉼표로 이은 정규 텍스트(공백 없음 —
    // IsAssetBundleList)이고 비면 없다. 대상 종류(FieldTargetType)가
    // SoftObjectReference·Struct·InstancedStruct이거나 Map 키가 SoftObjectReference인 필드에만
    // 쓰고, EditorOnly 필드에는 쓰지 않는다(등록 InvalidArgument). 저장 때 bundle 태그만 읽는 편집
    // 정보라 이 블록에 둔다(EM-D2).
    Span<const char> assetBundles{};
    // enum 콤보 후보 거름(EditorMetadata 2.11절 — UE ValidEnumValues·InvalidEnumValues)의 열거자
    // 값이다(지정자에 쓴 순서). 둘 중 하나만 쓰고, 대상 종류가 Flags 아닌 enum인 필드에만 있다.
    // 판정은 IsEnumValueOffered(Meta/TypeSchema.h)로 한다.
    Span<const int64> allowedValues{};
    Span<const int64> excludedValues{};
};

// 한 타입이 선언하는 버튼 수 상한이다(TypeEditorMeta::buttons — 등록 검사).
inline constexpr usize MaxTypeEditorButtons = 256;

// 세부 패널이 버튼으로 보이는 함수 하나다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절 — UE
// CallInEditor). 매개변수와 돌려주는 값이 없거나 `Result<void>`를 돌려주는 instance 함수만이다.
// Sparks의 `@editorButton`과 C++의 `ROCKS_FUNCTION(EditorButton)`에서 온다.
struct EditorButtonMeta {
    // 함수 ID다. C++ 함수면 같은 타입의 FunctionSchema가 있고, Sparks 함수면 host가 찾는다.
    Guid function{};
    // 함수 이름이다(비지 않는다 — 같은 이름의 재정의를 하나로 접는 열쇠).
    Span<const char> name{};
    // 버튼 글이다. 비면 소비처가 name에서 기본 표시 이름을 만든다.
    Span<const char> displayName{};
    Span<const char> category{};
    Span<const char> help{};
    // 범주 안 순서다(작은 값이 앞 — UE DisplayPriority). 같으면 이름 순이다.
    int32 priority = 0;
};

// 타입(클래스·struct) 편집 메타다(EditorMetadata 2.9절, UiToolkit 7.3 (c)·(e)). 범주 목록은 ';'로
// 이은 정규 범주 경로다.
struct TypeEditorMeta {
    Span<const char> displayName{};
    Span<const char> category{};
    Span<const char> help{};
    Span<const char> hideCategories{};
    Span<const char> showCategories{};
    Span<const char> autoExpandCategories{};
    Span<const char> autoCollapseCategories{};
    Span<const char> prioritizeCategories{};
    // TypeEditFlags다.
    uint32 flags = 0;
    // 이 타입이 선언한(상속하지 않은) 필드 가운데 편집 블록이 있는 필드의 ID를 선언 순서로 둔
    // 목록이다(EditorMetadata 1.1절 — 표시 순서 2.2절). 필드 표(TypeSchema::fields)는 안정 ID
    // 순이라 선언 순서를 여기 싣는다. 기반 클래스 목록을 잇지 않는다 — 소비처(Inspector)가 기반부터
    // 각 타입의 목록을 잇는다. 비면 순서 정보가 없다(소비처는 필드 표 순서를 쓴다). 등록 검사: 모든
    // ID가 그 타입 필드 표에 있고 중복이 없다.
    Span<const Guid> fieldOrder{};
    // Inspector에 보이지 않는 필드(기반 포함)의 ID다(EditorMetadata 2.12절 — ROCKS_CLASS
    // HideFields·ShowFields를 부모와 병합한 값, 클래스만). 판정은 IsFieldHiddenByType으로 한다.
    Span<const Guid> hiddenFields{};
    // 이 클래스에서 여러 줄로 편집하는 기반 필드의 ID다(MultiLineFields 병합 값). 판정은
    // FieldEditFlagsFor로 한다.
    Span<const Guid> multiLineFields{};
    // 이 클래스가 선언한(상속하지 않은) 버튼 함수다(클래스만). 사슬의 버튼은 CollectEditorButtons
    // (Object/EditorButtons.h)가 잇는다.
    Span<const EditorButtonMeta> buttons{};
};

// enum 편집 메타다(EditorMetadata 2.8절). enumeratorHelp는 비었거나 EnumSchema::values와 같은 수·
// 순서다.
struct EnumEditorMeta {
    Span<const char> displayName{};
    Span<const char> category{};
    Span<const char> help{};
    Span<const Span<const char>> enumeratorHelp{};
};

// 끌기 범위다(EditorMetadata 2.3절 결합 규칙 1·3). low·high는 끌기 값이 없으면 강제 값이고,
// ranged는 양 끝이 다 정해졌을 때만 참이다(범위 슬라이더). 한쪽만 있으면 범위 없는 끌기이고 강제
// 범위는 그대로 지킨다.
struct EditSliderRange {
    EditNumber low{};
    EditNumber high{};
    bool ranged = false;
};

// meta의 실효 끌기 범위다.
//
// 사용 예(숫자 입력 부품):
//   const EditSliderRange slider = EffectiveSliderRange(*field.editor);
//   if (slider.ranged) { /* 슬라이더 막대 low..high */ }
constexpr EditSliderRange EffectiveSliderRange(const FieldEditorMeta& meta) noexcept {
    EditSliderRange range;
    range.low = meta.sliderMin.kind != EditNumber::Kind::None ? meta.sliderMin : meta.min;
    range.high = meta.sliderMax.kind != EditNumber::Kind::None ? meta.sliderMax : meta.max;
    range.ranged =
        range.low.kind != EditNumber::Kind::None && range.high.kind != EditNumber::Kind::None;
    return range;
}

// 구체 타입 블록 type이 field를 Inspector에서 숨기는지다(EditorMetadata 2.12절). type이 null이면
// 숨기지 않는다. Sparks 클래스처럼 블록이 없는 타입은 호출자가 블록이 있는 가장 가까운 조상 블록을
// 넘긴다(2.12절 9). 여러 대상 선택은 대상 하나라도 숨기면 행을 숨긴다(2.12절 8).
//
// 사용 예:
//   if (IsFieldHiddenByType(schema.editor, field.id)) { continue; }   // 행을 만들지 않는다
constexpr bool IsFieldHiddenByType(const TypeEditorMeta* type, const Guid& field) noexcept {
    if (type == nullptr) {
        return false;
    }

    for (const Guid& hidden : type->hiddenFields) {
        if (hidden == field) {
            return true;
        }
    }

    return false;
}

// 구체 타입 블록 type에서 field의 실효 FieldEditFlags다: 필드 블록 플래그에 타입이 준 MultiLine을
// 더한다(EditorMetadata 2.12절). type이 null이면 필드 플래그 그대로다.
//
// 사용 예:
//   const uint32 flags = FieldEditFlagsFor(*field.editor, schema.editor, field.id);
//   if (HasFlag(flags, FieldEditFlags::MultiLine)) { /* 여러 줄 입력 */ }
constexpr uint32 FieldEditFlagsFor(const FieldEditorMeta& meta, const TypeEditorMeta* type,
                                   const Guid& field) noexcept {
    uint32 flags = meta.flags;
    if (type == nullptr) {
        return flags;
    }

    for (const Guid& multiLine : type->multiLineFields) {
        if (multiLine == field) {
            flags |= static_cast<uint32>(FieldEditFlags::MultiLine);
        }
    }

    return flags;
}

} // namespace rocks

// 생성 코드가 편집 블록 포인터를 쓰는 자리다. 편집 데이터가 꺼진 빌드에서는 블록 변수를 만들지
// 않으므로 인자를 버리고 nullptr이 된다.
#if ROCKS_WITH_EDITOR_DATA
#define ROCKS_EDITOR_META(pointer) pointer
#else
#define ROCKS_EDITOR_META(pointer) nullptr
#endif
