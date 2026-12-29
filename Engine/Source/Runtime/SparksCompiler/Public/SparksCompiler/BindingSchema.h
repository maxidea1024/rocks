#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>

// 엔진 binding schema 파일(`<모듈>.sparkbind.json`)이다(Docs/Design/SparksLanguage 10.2절
// "binding schema 파일 형식", 18.1절, 진단 S1120).
//
// 사용 예:
//   BindingSchema schema(allocator);
//   auto read = ReadBindingSchema(sources, schemaId, diagnostics, schema);
//   if (read && read.Value()) {
//       for (const SchemaType& type : schema.Types()) {
//           Use(schema.Text(type.name));
//       }
//   }
//
// 생성 파일과 별도로, C++ 함수 없이 실행 host가 정의하는 함수·이벤트·유지 자원 타입은 사람이
// `<모듈>.sparkbind.json5`에 적는다(Docs/Design/ScriptRuntime/53-EI12.ko.md 53.3절). 최상위에
// `hostDefined: true`가 있고, `extends` 항목으로 다른 파일의 타입에 함수·이벤트를 더할 수 있다:
//   { extends: "World", functions: [ { name: "SpawnActor", id: "…", … } ] }
//
// 구조: 타입·필드·함수·매개변수·타입 매개변수·이벤트·enum case를 평평한 배열에 담고, 타입·함수·
// 이벤트가 자기 항목의 구간(first, count)을 가진다. 글자는 Text(SchemaText)로 읽는다. 타입 표기는
// 문법만 검사한 문자열이며 이름 해석은 뒤 단계(LC2b)가 한다.
//
// 수명: 값은 schema 객체가 가진다(원문과 무관). 한 객체는 한 스레드에서 쓴다.

namespace rocks::sparks {

// 이 reader가 아는 schema 형식 번호다(`format`).
inline constexpr uint32 BindingSchemaFormat = 1;

// host가 정의하는 선언 파일(JSON5)의 이름 끝이다. 이 이름의 파일만 `hostDefined`·`extends`를 쓴다.
inline constexpr StringView HostDefinedSchemaExtension = ".sparkbind.json5";

// TypeId·FieldId·FunctionId 표기의 16진 자리 수다(`.rocksids.json`과 같다).
inline constexpr usize StableIdHexDigits = 32;

enum class SchemaTypeKind : uint8 {
    Object,
    Asset,
    Struct,
    Enum,
    Interface
};

enum class SchemaPublisher : uint8 {
    All,
    Server,
    Owner
};

// schema 글자 하나(이름·ID·타입 표기)다. length가 0이면 없음이다.
struct SchemaText {
    uint32 offset = 0;
    uint32 length = 0;
};

struct SchemaType {
    SchemaText name;
    SchemaText id;
    SchemaText base; // 없으면 길이 0
    SchemaTypeKind kind = SchemaTypeKind::Object;
    bool scriptExtensible = false;
    bool constructible = true;
    bool held = false; // 값이 유지 자원이다(LC3c)
    // 객체가 World 안에만 있다(`object`만). 파생 Sparks class가 문맥 이름 World·Session·Time을
    // 쓴다(SL 3.9절).
    bool worldAccess = false;
    // Sparks class가 구현할 수 있는 interface다(`interface`만 — 엔진 NativeOnly interface는 false,
    // Docs/Design/InterfaceReflection.ko.md 10절).
    bool scriptImplementable = true;
    uint32 firstField = 0;
    uint32 fieldCount = 0;
    uint32 firstFunction = 0;
    uint32 functionCount = 0;
    uint32 firstEvent = 0;
    uint32 eventCount = 0;
    uint32 firstCase = 0;
    uint32 caseCount = 0;
    // 구현한 노출 interface 이름(`interfaces` — `object`·`asset`만, Implemented()의 구간)이다.
    uint32 firstInterface = 0;
    uint32 interfaceCount = 0;
    // 이 타입을 상속한 class의 필드·이벤트가 쓸 수 없는 이름(`hiddenNames` — `object`·`asset`만,
    // HiddenNames()의 구간)이다. Sparks에 보이지 않는 엔진 필드의 이름이다(SparksBinding 13절).
    uint32 firstHiddenName = 0;
    uint32 hiddenNameCount = 0;
    SourceSpan span;     // `name` 값
    SourceSpan idSpan;   // `id` 값
    SourceSpan baseSpan; // `base` 값(없으면 빈 범위)
};

struct SchemaField {
    SchemaText name;
    SchemaText id; // computed면 길이 0
    SchemaText type;
    // 계산 속성의 접근자 FunctionId다(SparksBinding B34 — 실행 host가 GETF·SETF에서 부른다).
    // computed가 아니면 길이 0, setter는 쓰기 가능한 계산 속성만 있다.
    SchemaText getter;
    SchemaText setter;
    bool readWrite = false;
    bool computed = false;
    bool changed = false;
    SourceSpan span;
    SourceSpan idSpan;     // computed면 빈 범위
    SourceSpan typeSpan;   // `type` 값
    SourceSpan getterSpan; // `getter` 값(없으면 빈 범위)
    SourceSpan setterSpan; // `setter` 값(없으면 빈 범위)
};

struct SchemaParameter {
    SchemaText name;
    SchemaText type;
    bool perSecond = false;
    SourceSpan span;
    SourceSpan typeSpan; // `type` 값
};

struct SchemaTypeParameter {
    SchemaText name;
    SchemaText constraint; // 없으면 길이 0
    SourceSpan span;
    SourceSpan constraintSpan; // `constraint` 값(없으면 빈 범위)
};

// 엔진 함수의 효과 표시(schema `effects` — Docs/Design/SparksLanguage 3.13절)다.
struct SchemaEffects {
    static constexpr uint8 Spawn = 1u << 0;     // Actor 생성(`World.Spawn`)
    static constexpr uint8 Acquire = 1u << 1;   // 유지 자원 획득(`Start*`)
    static constexpr uint8 Readiness = 1u << 2; // 준비 대기(`Sequencer.Prepare` 등)
    static constexpr uint8 Io = 1u << 3;        // 입출력
    static constexpr uint8 WallClock = 1u << 4; // 실제 시간
};

struct SchemaFunction {
    SchemaText name;
    SchemaText id;
    SchemaText returns; // 없으면 void
    bool isStatic = false;
    bool isAsync = false;
    bool overridable = false; // Sparks `override fn`의 대상이 될 수 있는지(LC2b, SD65)
    // 재정의 가능 C++ 함수의 표지(ScriptRuntime 40장 33.6절 a-D2 — overridable과 함께만): 순수 가상
    // (구현 강제), const 함수(const 재정의 문맥), IR-D14 재정의의 interface Sparks 이름(없으면 빈
    // 값).
    bool isAbstract = false;
    bool isConst = false;
    SchemaText interfaceName;
    bool pure = false;     // 관찰 가능한 상태를 바꾸지 않는다(LC3b)
    bool oneShot = false;  // handle 없는 일회성 효과(LC3b)
    bool deferred = false; // 요청이 스크립트 단계 끝에 적용된다(SL 10.2절 — 표지, 검사 없음)
    bool fullOnly = false; // core 패키지에서 부를 수 없다(SL 1.3절 — S1113, host 정의 함수만)
    uint8 effects = 0;     // SchemaEffects 비트(LC3b)
    uint32 firstTypeParameter = 0;
    uint32 typeParameterCount = 0;
    uint32 firstParameter = 0;
    uint32 parameterCount = 0;
    SourceSpan span;
    SourceSpan idSpan;
    SourceSpan returnsSpan; // `returns` 값(없으면 빈 범위)
};

struct SchemaEvent {
    SchemaText name;
    SchemaText id;
    SchemaPublisher publisher = SchemaPublisher::All;
    uint32 firstParameter = 0;
    uint32 parameterCount = 0;
    SourceSpan span;
    SourceSpan idSpan;
};

// object·asset 타입이 구현한 interface 이름 하나다(`interfaces` 원소 — 이름 해석은 Compilation이
// 모든 schema를 읽은 뒤 한다).
struct SchemaImplemented {
    SchemaText name;
    SourceSpan span;
};

struct SchemaCase {
    SchemaText name;
    SourceSpan span;
};

// 다른 schema 파일의 타입에 더하는 함수·이벤트 묶음 하나다(`extends` 항목 — hostDefined 파일만).
// 대상 이름의 해석은 Compilation이 모든 schema를 읽은 뒤 한다.
struct SchemaTypeExtension {
    SchemaText target;
    uint32 firstFunction = 0;
    uint32 functionCount = 0;
    uint32 firstEvent = 0;
    uint32 eventCount = 0;
    SourceSpan span; // `extends` 값
};

namespace detail {
class SchemaReader;
} // namespace detail

class ROCKS_SPARKSCOMPILER_API BindingSchema final {
public:
    explicit BindingSchema(Allocator& allocator) noexcept;

    BindingSchema(const BindingSchema&) = delete;
    BindingSchema& operator=(const BindingSchema&) = delete;
    BindingSchema(BindingSchema&&) noexcept = default;
    BindingSchema& operator=(BindingSchema&&) noexcept = default;
    ~BindingSchema() noexcept = default;

    SourceId Source() const noexcept {
        return source_;
    }

    StringView Package() const noexcept {
        return Text(package_);
    }

    StringView Module() const noexcept {
        return Text(module_);
    }

    // 실행 host가 정의하는 것을 사람이 적은 선언 파일인지다(`hostDefined`).
    bool IsHostDefined() const noexcept {
        return hostDefined_;
    }

    // `module` 값의 원문 범위다(파일 사이 모듈 이름 중복의 위치).
    SourceSpan ModuleSpan() const noexcept {
        return moduleSpan_;
    }

    Span<const SchemaType> Types() const noexcept {
        return types_.View();
    }

    Span<const SchemaField> Fields() const noexcept {
        return fields_.View();
    }

    Span<const SchemaFunction> Functions() const noexcept {
        return functions_.View();
    }

    // 함수와 이벤트의 매개변수다(각자 first·count 구간).
    Span<const SchemaParameter> Parameters() const noexcept {
        return parameters_.View();
    }

    Span<const SchemaTypeParameter> TypeParameters() const noexcept {
        return typeParameters_.View();
    }

    Span<const SchemaEvent> Events() const noexcept {
        return events_.View();
    }

    Span<const SchemaTypeExtension> Extensions() const noexcept {
        return extensions_.View();
    }

    Span<const SchemaCase> Cases() const noexcept {
        return cases_.View();
    }

    // object·asset 타입의 구현 interface 이름이다(타입마다 firstInterface·interfaceCount 구간).
    Span<const SchemaImplemented> Implemented() const noexcept {
        return implemented_.View();
    }

    // object·asset 타입의 숨은 이름이다(타입마다 firstHiddenName·hiddenNameCount 구간). C++ 쪽
    // 이름이라 소문자로 시작할 수 있고, 견줄 때는 대소문자를 무시한다.
    Span<const SchemaText> HiddenNames() const noexcept {
        return hiddenNames_.View();
    }

    StringView Text(SchemaText text) const noexcept {
        return StringView(text_.Data() + text.offset, text.length);
    }

private:
    friend class detail::SchemaReader;

    Array<char> text_;
    Array<SchemaType> types_;
    Array<SchemaField> fields_;
    Array<SchemaFunction> functions_;
    Array<SchemaParameter> parameters_;
    Array<SchemaTypeParameter> typeParameters_;
    Array<SchemaEvent> events_;
    Array<SchemaCase> cases_;
    Array<SchemaImplemented> implemented_;
    Array<SchemaText> hiddenNames_;
    Array<SchemaTypeExtension> extensions_;
    SchemaText package_;
    SchemaText module_;
    SourceSpan moduleSpan_;
    bool hostDefined_ = false;
    SourceId source_;
};

// id 파일(binding schema)을 읽어 out을 채운다. 형식 오류는 diagnostics에 S1120으로 붙이고(오류마다
// 하나, 계속 읽어 모두 알린다) false를 돌려준다 — 그때 out의 내용은 정해지지 않는다. 한 파일 안의
// 검사만 한다(여러 파일 사이의 이름·ID 중복은 Compilation이 본다). 파일은 IsUsable()이어야 한다
// (아니면 InvalidArgument). 실패: 할당 실패.
ROCKS_SPARKSCOMPILER_API Result<bool> ReadBindingSchema(const SourceSet& sources, SourceId id,
                                                        DiagnosticList& diagnostics,
                                                        BindingSchema& out) noexcept;

// TypeId 등 안정 ID 표기(32자리 소문자 16진, 모두 0은 아님 — `.rocksids.json`과 같다)인지다.
ROCKS_SPARKSCOMPILER_API bool IsStableIdText(StringView text) noexcept;

} // namespace rocks::sparks
