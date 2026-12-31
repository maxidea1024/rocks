#include "PlumeCookLog.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScriptRole.generated.h>
#include <PlumeCook/PlumeScriptSourceImporter.h>

#if ROCKS_WITH_EDITOR_DATA

#include <ContentHashing/DeriveGuid.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CodeTextId.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphText.h>
#include <Plume/PlumeDefaultMode.generated.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumeSchemaCatalog.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>

#include "PlumeScriptSourcePortDefaults.h"

#endif

// Plume 스크립트 텍스트 원본 임포터다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.13-BasicModules.ko.md PU4f1a).
namespace rocks {

namespace {

constexpr Guid ScriptSourceImporterId{0x3e9a51c7d24b4f86ull, 0x9b02e6f1c58d7a43ull};
constexpr StringView ScriptSourceExtensions[] = {"rplumescript"};

#if ROCKS_WITH_EDITOR_DATA

constexpr StringView ScriptSourceTopKeys[] = {"format", "formatVersion", "properties", "version",
                                              "graph"};
constexpr StringView ScriptSourceVersionKeys[] = {"id", "properties", "variables", "portDefaults"};
// version.variables 원소의 키다(06.12.16 PU4f2c1).
constexpr StringView ScriptSourceVariableKeys[] = {"name", "type", "defaultMode", "defaultBinding"};
// 속성 칸에서 쓸 수 없는 PlumeScript 칸이다(첫 경로 조각 — 대소문자 무시). 버전 목록·노출 버전은
// 임포터가 정하고, 즉시 상수는 단계 스크립트 칸이다.
constexpr StringView ScriptSourceReservedScript[] = {"versions", "exposedVersion",
                                                     "versioningEnabled", "liveConstants"};
// 버전 속성 칸에서 쓸 수 없는 PlumeScriptVersion 칸이다. 그래프·배치는 "graph" 칸이, 변수
// 메타데이터는 "version.variables" 칸이, 포트 기본값은 "version.portDefaults" 칸이 정한다(첫 경로
// 조각 — 그래프처럼 원본이 전부 정한다, 09.11.8절).
// 버전 id는 "version.id" 칸과 version 칸 전체 대입(struct 기본값으로 되돌리면 id가 0이 된다)을
// 막는다 — version.major·minor는 받는다.
constexpr StringView ScriptSourceReservedVersion[] = {"graph", "graphLayout", "variables",
                                                      "portDefaults"};
constexpr StringView ScriptSourceVersionPaths[] = {"version", "version.id"};
// Text 칸 하나다: 원본 철자와 PlumeScriptVersion 필드.
struct ScriptSourceTextField {
    StringView name;
    Text PlumeScriptVersion::* member = nullptr;
};

// Text 칸이다(PlumeScriptVersion의 최상위 Text 필드 전부 — 결정적 id의 Localized로 둔다, 06.12.13).
// 필드는 이 표로만 찾는다(표에 없는 이름은 오류 — 9.21.14절 PUD392).
constexpr ScriptSourceTextField ScriptSourceTextFields[] = {
    {"category", &PlumeScriptVersion::category},
    {"description", &PlumeScriptVersion::description},
    {"keywords", &PlumeScriptVersion::keywords},
    {"changeNote", &PlumeScriptVersion::changeNote},
    {"deprecationNote", &PlumeScriptVersion::deprecationNote},
    {"experimentalNote", &PlumeScriptVersion::experimentalNote},
    {"usageNote", &PlumeScriptVersion::usageNote},
};
// 안쪽 Text 칸(모듈 의존 설명)의 필드 경로 조각이다: moduleDependencies[<의존 id>].description.
constexpr StringView ScriptSourceDependencyField = "moduleDependencies";
constexpr StringView ScriptSourceDependencyText = "description";
// 임포터가 직접 읽는 역할 칸이다(대소문자 무시 — 그래프 역할 검사가 게시 전 값을 쓴다).
constexpr StringView ScriptSourceRoleField = "role";
// 새 버전 하위 객체 이름의 앞부분이다(뒤에 버전 id 32자리 16진수 — 옛 버전과 이름이 겹치지 않아
// 옛 버전을 모든 검사가 끝난 뒤에 지울 수 있다).
constexpr StringView ScriptSourceVersionObjectPrefix = "Version_";
// 버전 객체 이름이 이미 있을 때 붙이는 `_N`의 상한이다(UE MakeUniqueObjectName 꼴).
constexpr uint32 ScriptSourceVersionNameAttempts = 64;

// 경로의 첫 조각(`.`·`[` 앞)이다.
StringView ScriptSourceHead(StringView path) noexcept {
    usize cut = 0;
    while (cut < path.ByteCount() && path.Data()[cut] != '.' && path.Data()[cut] != '[') {
        ++cut;
    }

    return StringView(path.Data(), cut);
}

bool ScriptSourceInList(StringView value, Span<const StringView> list) noexcept {
    for (const StringView item : list) {
        if (EqualsIgnoringAsciiCase(value, item)) {
            return true;
        }
    }

    return false;
}

bool ScriptSourceScriptReserved(StringView path) noexcept {
    return ScriptSourceInList(ScriptSourceHead(path),
                              Span<const StringView>(ScriptSourceReservedScript));
}

// 버전 칸 path가 쓸 수 없는 칸인가(graph·graphLayout 아래 전부, version 전체·version.id — 대소문자
// 무시).
bool ScriptSourceVersionReserved(StringView path) noexcept {
    return ScriptSourceInList(ScriptSourceHead(path),
                              Span<const StringView>(ScriptSourceReservedVersion)) ||
           ScriptSourceInList(path, Span<const StringView>(ScriptSourceVersionPaths));
}

// path가 최상위 Text 칸이면 그 필드 이름(정해진 철자)이다. 아니면 빈 값이다.
StringView ScriptSourceTextFieldName(StringView path) noexcept {
    for (const ScriptSourceTextField& field : ScriptSourceTextFields) {
        if (EqualsIgnoringAsciiCase(path, field.name)) {
            return field.name;
        }
    }

    return StringView();
}

// 정해진 철자 name의 Text 필드다. 표에 없으면 null이다.
Text PlumeScriptVersion::* ScriptSourceTextMember(StringView name) noexcept {
    for (const ScriptSourceTextField& field : ScriptSourceTextFields) {
        if (name == field.name) {
            return field.member;
        }
    }

    return nullptr;
}

// 속성 값의 대입 텍스트다(asset-set 값 표기 — 문자열은 그대로, 수는 원문 토큰, 불은 true/false).
// 다른 종류면 거짓이다.
bool ScriptSourceValueText(const JsonValue& value, StringView& out) noexcept {
    if (value.IsString()) {
        out = value.GetString();
        return true;
    }

    if (value.IsBool()) {
        out = value.GetBool() ? StringView("true") : StringView("false");
        return true;
    }

    if (value.IsNumber()) {
        out = value.RawNumber();
        return true;
    }

    return false;
}

// 원본 형식 오류다(영어 Log와 InvalidSource).
Result<void> ScriptSourceFail(AssetImportContext& context, StringView reason,
                              uint64 detail = 0) noexcept {
    Log::Error(LogPlumeCook, "Plume script source {Path} is invalid: {Reason}",
               context.Sources()[0].path, reason);
    return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, detail);
}

// 원본과 무관한 실패(Registry·등록표 — 할당 실패 밖은 영어 Log)다. 진단 code는 없다.
Result<void> ScriptSourceStepFail(AssetImportContext& context, StringView step,
                                  ErrorCode error) noexcept {
    if (error != ErrorCode::OutOfMemory) {
        Log::Error(LogPlumeCook, "Plume script source {Path}: {Step} failed ({Error})",
                   context.Sources()[0].path, step, ErrorCodeName(error));
    }

    return context.Fail(AssetDiagnosticCode::None, error, 0);
}

bool ScriptSourceKnownKeys(const JsonValue& object, Span<const StringView> keys) noexcept {
    for (usize index = 0; index < object.Size(); ++index) {
        bool known = false;
        for (const StringView key : keys) {
            known = known || object.KeyAt(index) == key;
        }

        if (!known) {
            return false;
        }
    }

    return true;
}

// T 객체를 쓰기로 빌려 fn(T&)를 부른다(fn은 Result<void>를 돌려준다). 빌리지 못하면 step 이름으로
// 로그를 남긴다.
template <class T, class Fn>
Result<void> ScriptSourceWith(AssetImportContext& context, ObjectHandle handle, StringView step,
                              Fn&& fn) noexcept {
    auto borrowed = context.Registry().ResolveForWrite<T>(context.Access(), handle);
    if (!borrowed) {
        return ScriptSourceStepFail(context, step, borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return ScriptSourceStepFail(context, step, pointer.Error());
    }

    return fn(*pointer.Value());
}

// 원본 스크립트 변수 index번째의 형식 오류다(영어 Log와 InvalidSource).
Result<void> ScriptSourceVariableFail(AssetImportContext& context, usize index,
                                      StringView reason) noexcept {
    Log::Error(LogPlumeCook, "Plume script source {Path} variable {Index} is invalid: {Reason}",
               context.Sources()[0].path, index, reason);
    return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
}

// version.variables(스크립트 변수 메타데이터 배열 — 06.12.16 PU4f2c1)를 out에 읽는다. 원소는
// {"name", "type", "defaultMode"(생략하면 Value), "defaultBinding"} 객체다. 이름이 빔·모르는 타입·
// (name, type) 겹침(이름은 byte 비교)은 InvalidSource다. 빈 binding은 None이다(Binding 모드도 —
// 06.12.20 PUD117).
Result<void> ScriptSourceReadVariables(AssetImportContext& context, NamePool& names,
                                       const JsonValue& variables,
                                       Array<PlumeScriptVariable>& out) noexcept {
    if (!variables.IsValid()) {
        return Result<void>::Success();
    }

    if (!variables.IsArray()) {
        return ScriptSourceFail(context, "version.variables must be an array");
    }

    for (usize index = 0; index < variables.Size(); ++index) {
        const JsonValue element = variables.At(index);
        if (!element.IsObject() ||
            !ScriptSourceKnownKeys(element, Span<const StringView>(ScriptSourceVariableKeys))) {
            return ScriptSourceVariableFail(
                context, index, "it must be an object of name, type, defaultMode, defaultBinding");
        }

        const JsonValue name = element.Find("name");
        const JsonValue type = element.Find("type");
        const JsonValue mode = element.Find("defaultMode");
        const JsonValue binding = element.Find("defaultBinding");
        if (!name.IsString() || name.GetString().IsEmpty()) {
            return ScriptSourceVariableFail(context, index, "name must be a non-empty string");
        }

        const auto typeId = type.IsString() ? PlumeTypeRegistry::Find(type.GetString())
                                            : Result<PlumeTypeId>::Failure(ErrorCode::NotFound);
        if (!typeId) {
            return ScriptSourceVariableFail(context, index, "type must be a registered type name");
        }

        if ((mode.IsValid() && !mode.IsString()) || (binding.IsValid() && !binding.IsString())) {
            return ScriptSourceVariableFail(context, index,
                                            "defaultMode and defaultBinding must be strings");
        }

        PlumeScriptVariable variable;
        if (mode.IsValid()) {
            const StringView modeName = mode.GetString();
            const EnumeratorSchema* found =
                FindEnumerator(GeneratedType<PlumeDefaultMode>::Schema(),
                               Span<const char>(modeName.Data(), modeName.ByteCount()));
            if (found == nullptr || HasFlag(found->flags, EnumeratorFlags::Hidden)) {
                return ScriptSourceVariableFail(context, index,
                                                "defaultMode is not a default mode name");
            }

            variable.defaultMode = static_cast<PlumeDefaultMode>(found->value);
        }

        // 빈 binding의 Binding은 받는다(UE DefaultBinding이 무효인 변수 — 컴파일러는 Value로
        // 읽는다, 06.12.20 PUD117).
        const StringView bindingText = binding.IsValid() ? binding.GetString() : StringView();

        // 같은 (name, type)이 앞에 있으면 겹침이다(UE 변수 표 열쇠가 유일하다). 앞 원소는 이미
        // 검사를 지났다.
        for (usize before = 0; before < index; ++before) {
            const JsonValue earlier = variables.At(before);
            const auto earlierType = PlumeTypeRegistry::Find(earlier.Find("type").GetString());
            if (earlier.Find("name").GetString() == name.GetString() && earlierType &&
                earlierType.Value() == typeId.Value()) {
                return ScriptSourceVariableFail(context, index,
                                                "another variable has the same name and type");
            }
        }

        auto internedName = names.TryIntern(name.GetString());
        if (!internedName) {
            return Result<void>::Failure(internedName.Error());
        }

        auto internedType = names.TryIntern(type.GetString());
        if (!internedType) {
            return Result<void>::Failure(internedType.Error());
        }

        variable.name = internedName.Value();
        variable.type = internedType.Value();
        if (!bindingText.IsEmpty()) {
            auto internedBinding = names.TryIntern(bindingText);
            if (!internedBinding) {
                return Result<void>::Failure(internedBinding.Error());
            }

            variable.defaultBinding = internedBinding.Value();
        }

        if (!out.TryPushBack(variable)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 원본 Text 칸 하나다(정해진 철자의 필드 이름·원문·detail 번호).
struct ScriptSourceText {
    StringView field;
    StringView source;
    uint64 detail = 0;
};

// 원본 역할 칸이다(given이면 value — 06.12.13 원본 형식 규칙).
struct ScriptSourceRole {
    bool given = false;
    PlumeScriptRole value = PlumeScriptRole::Module;
};

// 역할 칸 값(열거자 도구 이름 — 대소문자 무시, 숨김 열거자는 받지 않음)을 role에 둔다.
Result<void> ScriptSourceReadRole(AssetImportContext& context, const JsonValue& value,
                                  uint64 detail, ScriptSourceRole& role) noexcept {
    if (!value.IsString()) {
        return ScriptSourceFail(context, "the role is not a string", detail);
    }

    const StringView name = value.GetString();
    const EnumeratorSchema* found = FindEnumerator(GeneratedType<PlumeScriptRole>::Schema(),
                                                   Span<const char>(name.Data(), name.ByteCount()));
    if (found == nullptr || HasFlag(found->flags, EnumeratorFlags::Hidden)) {
        return ScriptSourceFail(context, "the role is not a script role name", detail);
    }

    role.given = true;
    role.value = static_cast<PlumeScriptRole>(found->value);
    return Result<void>::Success();
}

// object(속성 칸)를 대입 목록과 Text 칸 목록으로 나눈다. reserved는 쓸 수 없는 칸 판정이고
// textFields가 거짓이면 Text 칸을 따로 다루지 않는다. role이 있으면 역할 칸을 그것에 읽는다.
// firstDetail은 첫 키의 detail 번호다.
Result<void> ScriptSourceSplit(AssetImportContext& context, const JsonValue& object,
                               uint64 firstDetail, bool (*reserved)(StringView) noexcept,
                               bool textFields, ScriptSourceRole* role,
                               Array<reflection_text::TextAssignment>& assignments,
                               Array<ScriptSourceText>& texts) noexcept {
    for (usize index = 0; index < object.Size(); ++index) {
        const StringView path = object.KeyAt(index);
        const uint64 detail = firstDetail + index;
        if (reserved(path)) {
            return ScriptSourceFail(context, "a property is reserved", detail);
        }

        if (role != nullptr && EqualsIgnoringAsciiCase(path, ScriptSourceRoleField)) {
            if (auto read = ScriptSourceReadRole(context, object.ValueAt(index), detail, *role);
                !read) {
                return read;
            }

            continue;
        }

        const StringView field = textFields ? ScriptSourceTextFieldName(path) : StringView();
        if (!field.IsEmpty()) {
            const JsonValue value = object.ValueAt(index);
            if (!value.IsString()) {
                return ScriptSourceFail(context, "a text property value is not a string", detail);
            }

            if (auto pushed = texts.TryPushBack(ScriptSourceText{field, value.GetString(), detail});
                !pushed) {
                return pushed;
            }

            continue;
        }

        reflection_text::TextAssignment assignment;
        assignment.path = path;
        assignment.sourceIndex = static_cast<uint32>(detail - 1);
        if (!ScriptSourceValueText(object.ValueAt(index), assignment.value)) {
            return ScriptSourceFail(context, "a property value is not a string, number or bool",
                                    detail);
        }

        if (auto pushed = assignments.TryPushBack(assignment); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// assignments를 object에 대입한다(진단의 sourceIndex + 1이 detail이다). publish가 거짓이면 준비만
// 한다(검증 — 게시하지 않는다).
Result<void> ScriptSourceAssign(AssetImportContext& context, ObjectHandle object,
                                Span<const reflection_text::TextAssignment> assignments,
                                bool publish = true) noexcept {
    if (assignments.IsEmpty()) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = context.Registry();
    reflection_text::TextCodecOptions codec;
    reflection_text::TextDiagnostics diagnostics(registry.ObjectAllocator());
    auto prepared = reflection_text::PrepareAssignments(
        reflection_text::AssignmentTarget::Live(registry, context.Access(), object), assignments,
        codec, diagnostics);
    if (!prepared) {
        if (prepared.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(prepared.Error());
        }

        uint64 first = 0;
        if (diagnostics.Count() > 0) {
            const reflection_text::TextDiagnostic diagnostic = diagnostics.Get(0);
            first = diagnostic.source.sourceIndex + 1ull;
            Log::Error(LogPlumeCook, "Plume script source {Path} property {Property}: {Message}",
                       context.Sources()[0].path, diagnostic.path, diagnostic.message);
        }

        return ScriptSourceFail(context, "a property assignment does not apply", first);
    }

    if (!publish) {
        return Result<void>::Success();
    }

    if (auto published = prepared.Value().Publish(); !published) {
        return ScriptSourceStepFail(context, "publishing the property assignments",
                                    published.Error());
    }

    return Result<void>::Success();
}

// 원문 source의 Text다: 빈 원문은 빈 Text(asset-set과 같다), 아니면 id = DeriveGuid(도메인,
// [에셋 id, "", 필드 경로])·revision = 원문 파생 값의 Localized(Localization 6.4절). Text 노드는
// Localization 전역 allocator에서 온다(가져오기 allocator 밖).
Result<Text> ScriptSourceLocalized(AssetId asset, StringView field, StringView source) noexcept {
    if (source.IsEmpty()) {
        return Result<Text>::Success(Text());
    }

    const GuidByteArray assetBytes = GuidBytes(asset.value);
    const Span<const uint8> parts[] = {
        assetBytes.View(), Span<const uint8>(),
        Span<const uint8>(reinterpret_cast<const uint8*>(field.Data()), field.ByteCount())};
    const TextId id = DeriveGuid(PlumeScriptSourceTextDomain, Span<const Span<const uint8>>(parts));
    return Text::Localized(id, CodeTextSourceRevision(source), source);
}

// Text 만들기 실패다(할당 실패는 그대로, 그 밖은 원문 오류).
Result<void> ScriptSourceTextFail(AssetImportContext& context, ErrorCode error,
                                  uint64 detail) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    return ScriptSourceFail(context, "a text property value is not valid text", detail);
}

// 의존 설명 키의 이름 조각을 쓴다. `\`·`#`·`]` 앞에 `\`를 붙여 이름에 든 `#n`·`]`가 다른 의존의
// 키(같은 이름 n번째 `#n`)와 겹치지 않게 한다(UTF-8 다중 byte는 이 ASCII byte를 담지 않는다). 그
// 사이의 구간은 통째로 붙인다(byte 하나씩 붙이면 여러 byte 글자가 잘못된 UTF-8로 거절된다).
Result<void> ScriptSourceAppendDependencyId(StringBuilderBase& field, StringView id) noexcept {
    usize start = 0;
    for (usize index = 0; index < id.ByteCount(); ++index) {
        const char symbol = id.Data()[index];
        if (symbol != '\\' && symbol != '#' && symbol != ']') {
            continue;
        }

        if (auto appended = field.TryAppend(id.SliceBytes(start, index - start)); !appended) {
            return appended;
        }

        if (auto escaped = field.TryAppend("\\"); !escaped) {
            return escaped;
        }

        // 이스케이프한 글자는 다음 구간의 첫 글자다.
        start = index;
    }

    return field.TryAppend(id.SliceBytes(start, id.ByteCount() - start));
}

// 원본 Text 칸을 버전 값에 쓰고, 대입으로 Invariant가 된 안쪽
// Text(moduleDependencies[<의존 id>].description — asset-set은 Text를 Invariant로 둔다)도 같은
// 규칙의 Localized로 바꾼다(06.12.13 원본 형식 규칙 — 같은 이름 n번째 의존은 #n 키).
Result<void> ScriptSourceWriteTexts(AssetImportContext& context, PlumeScriptVersion& value,
                                    AssetId asset, Span<const ScriptSourceText> texts,
                                    uint64 dependencyDetail) noexcept {
    for (const ScriptSourceText& text : texts) {
        auto made = ScriptSourceLocalized(asset, text.field, text.source);
        if (!made) {
            return ScriptSourceTextFail(context, made.Error(), text.detail);
        }

        Text PlumeScriptVersion::* member = ScriptSourceTextMember(text.field);
        if (member == nullptr) {
            return ScriptSourceFail(context, "a text property has no text field", text.detail);
        }

        value.*member = Move(made.Value());
    }

    // 의존 설명의 키는 의존 이름이다(같은 이름 n번째는 #n — UE는 이름이 비거나 겹치는 의존을 막지
    // 않는다).
    NamePool* names = context.Registry().Names();
    for (usize index = 0; index < value.moduleDependencies.Size(); ++index) {
        Text& description = value.moduleDependencies[index].description;
        TextPersistentView view;
        if (!description.TryGetPersistentForm(view) || view.form != TextPersistentForm::Invariant) {
            continue;
        }

        const Name id = value.moduleDependencies[index].id;
        usize occurrence = 1;
        for (usize earlier = 0; earlier < index; ++earlier) {
            occurrence += value.moduleDependencies[earlier].id == id ? 1u : 0u;
        }

        StringBuilder<> field(context.Registry().ObjectAllocator());
        auto formatted = field.TryAppendFormat("{}[", ScriptSourceDependencyField);
        if (formatted && !id.IsNone()) {
            auto lease = names->Acquire(id);
            if (!lease) {
                return ScriptSourceStepFail(context, "reading a module dependency id",
                                            lease.Error());
            }

            formatted = ScriptSourceAppendDependencyId(field, lease.Value().View());
        }

        if (formatted && occurrence > 1) {
            formatted = field.TryAppendFormat("#{}", occurrence);
        }

        if (formatted) {
            formatted = field.TryAppendFormat("].{}", ScriptSourceDependencyText);
        }

        if (!formatted) {
            return formatted;
        }

        auto made = ScriptSourceLocalized(asset, field.View(), view.source);
        if (!made) {
            return ScriptSourceTextFail(context, made.Error(), dependencyDetail);
        }

        description = Move(made.Value());
    }

    return Result<void>::Success();
}

// 그래프 진단을 영어 Log로 남기고 오류가 있었는지 돌려준다.
bool ScriptSourceLogDiagnostics(AssetImportContext& context,
                                const nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    bool failed = false;
    for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
        const bool error = item.severity == nodegraph::GraphDiagnosticSeverity::Error;
        failed = failed || error;
        if (error) {
            Log::Error(LogPlumeCook, "Plume script source {Path} graph node {Node}: {Message}",
                       context.Sources()[0].path, item.node, item.message.View());
        } else {
            Log::Warning(LogPlumeCook, "Plume script source {Path} graph node {Node}: {Message}",
                         context.Sources()[0].path, item.node, item.message.View());
        }
    }

    return failed;
}

// 종류 검사다: 모든 노드가 등록된 종류(또는 재경유)다. 공통 불변식은 모르는 종류를 미해석 노드로
// 두지만 원본은 컴파일되는 그래프여야 한다(06.12.13 종류 검사).
Result<void> ScriptSourceCheckTypes(AssetImportContext& context,
                                    const nodegraph::GraphDocument& document,
                                    const nodegraph::NodeTypeRegistry& types) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (types.FindNodeType(document.domain, node.type) != nullptr ||
                types.IsReroute(node.type)) {
                continue;
            }

            auto lease = types.Names().Acquire(node.type);
            if (!lease && lease.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(lease.Error());
            }

            Log::Error(LogPlumeCook,
                       "Plume script source {Path} graph node {Node} has unknown type {Type}",
                       context.Sources()[0].path, node.id,
                       lease ? lease.Value().View() : StringView());
            return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
        }
    }

    return Result<void>::Success();
}

// 역할 검사다: role이 라이브러리 역할이고, main graph의 꺼지지 않은 Plume.Output이 정확히 하나이며
// 그 역할이 role과 같다(06.12.13 역할 검사).
Result<void> ScriptSourceCheckRole(AssetImportContext& context,
                                   const nodegraph::GraphDocument& document,
                                   const nodegraph::NodeTypeRegistry& types,
                                   PlumeScriptRole role) noexcept {
    if (role != PlumeScriptRole::Module && role != PlumeScriptRole::Function &&
        role != PlumeScriptRole::DynamicInput) {
        return ScriptSourceFail(context, "role must be Module, Function or DynamicInput");
    }

    auto outputType = types.Names().TryFind(PlumeNodeTypeName(PlumeNodeKind::Output));
    const nodegraph::GraphReadView view(document, types);
    const nodegraph::Graph* graph = view.FindGraph(document.mainGraph);
    usize outputs = 0;
    bool matched = false;
    if (outputType && graph != nullptr) {
        for (const nodegraph::GraphNode& node : graph->nodes) {
            if (node.type != outputType.Value() ||
                node.enableState == nodegraph::NodeEnableState::Disabled) {
                continue;
            }

            ++outputs;
            auto reader = nodegraph::NodePropertyReader::Open(
                context.Registry().ObjectAllocator(), node.properties.bytes.View(),
                GeneratedType<PlumeOutputNodeProperties>::Schema());
            auto read = reader ? reader.Value().ReadInteger(
                                     "role", static_cast<int64>(PlumeScriptRole::Module))
                               : Result<int64>::Failure(reader.Error());
            if (!read) {
                if (read.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(read.Error());
                }

                return ScriptSourceFail(context, "an output node has unreadable properties");
            }

            matched = read.Value() == static_cast<int64>(role);
        }
    }

    if (outputs != 1) {
        return ScriptSourceFail(context,
                                "the main graph must have exactly one enabled output node");
    }

    if (!matched) {
        return ScriptSourceFail(context, "the output node role is not the script role");
    }

    return Result<void>::Success();
}

// 원본 graph 칸을 document·layout(임시 — 에셋은 아직 바꾸지 않는다)으로 읽고(정규 순서로 맞춘다)
// 공통 불변식·PlumeSchema로 검증한 뒤 종류·역할을 검사한다(오류 진단이 있으면 InvalidSource —
// 경고는 Log만).
Result<void> ScriptSourceReadGraph(AssetImportContext& context,
                                   const nodegraph::NodeTypeRegistry& types, const JsonValue& graph,
                                   PlumeScriptRole role, nodegraph::GraphDocument& document,
                                   nodegraph::GraphDocumentLayout& layout) noexcept {
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();
    nodegraph::GraphTextContext textContext(allocator, types.Names(), registry, context.Access());
    nodegraph::GraphTextDiagnostics textDiagnostics(allocator);
    if (auto read = nodegraph::ReadGraphDocumentJsonValue(textContext, graph, document, layout,
                                                          textDiagnostics);
        !read) {
        if (read.Error() != ErrorCode::InvalidArgument) {
            return read;
        }

        for (const nodegraph::GraphTextDiagnostic& item : textDiagnostics.items) {
            Log::Error(LogPlumeCook,
                       "Plume script source {Path} graph line {Line} column {Column}: {Message}",
                       context.Sources()[0].path, item.line, item.column, item.message.View());
        }

        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    nodegraph::GraphViolationList violations(allocator);
    nodegraph::GraphDiagnosticList diagnostics(allocator);
    if (auto valid =
            nodegraph::ValidateGraphDocument(document, &layout, types, allocator, violations);
        !valid) {
        if (valid.Error() != ErrorCode::InvalidArgument) {
            return valid;
        }

        if (auto appended = nodegraph::AppendViolationDiagnostics(violations, Guid{}, diagnostics);
            !appended) {
            return appended;
        }
    }

    const nodegraph::GraphSchema* schema = types.FindSchema(document.domain);
    if (schema == nullptr) {
        return ScriptSourceFail(context, "the graph domain is not Plume");
    }

    if (diagnostics.items.IsEmpty()) {
        const nodegraph::GraphReadView view(document, types);
        if (auto validated = schema->Validate(view, diagnostics); !validated) {
            return validated;
        }
    }

    if (ScriptSourceLogDiagnostics(context, diagnostics)) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    if (auto known = ScriptSourceCheckTypes(context, document, types); !known) {
        return known;
    }

    return ScriptSourceCheckRole(context, document, types, role);
}

// 그래프 단계다: 노드 등록표와 Plume schema를 이 호출 동안 등록하고 읽기·검증·종류·역할 검사를
// 한다.
Result<void> ScriptSourceGraph(AssetImportContext& context, NamePool& names, const JsonValue& graph,
                               PlumeScriptRole role, nodegraph::GraphDocument& document,
                               nodegraph::GraphDocumentLayout& layout) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    nodegraph::NodeTypeRegistry types(allocator, names);
    if (auto initialized = types.Initialize(); !initialized) {
        return ScriptSourceStepFail(context, "the node type registry", initialized.Error());
    }

    PlumeSchemaCatalog catalog(allocator);
    if (auto registered = catalog.Register(types, ModuleLease()); !registered) {
        return ScriptSourceStepFail(context, "registering the Plume schema", registered.Error());
    }

    auto result = ScriptSourceReadGraph(context, types, graph, role, document, layout);
    auto unregistered = catalog.Unregister(types);
    if (!result) {
        return result;
    }

    if (!unregistered) {
        return ScriptSourceStepFail(context, "unregistering the Plume schema",
                                    unregistered.Error());
    }

    return Result<void>::Success();
}

// 버전 교체 계획이다: kept는 같은 id 버전(없으면 null), removals는 versions에서 뗄 원소(kept의 첫
// 자리 밖 전부 — 같은 handle이 두 번이면 두 번), discards는 지울 옛 버전(Outer가 이 에셋인 살아
// 있는 객체만 — 다른 객체는 참조만 뗀다).
struct ScriptSourceVersionPlan {
    explicit ScriptSourceVersionPlan(Allocator& allocator) noexcept
        : removals(allocator), discards(allocator) {
    }

    ObjectHandle kept{};
    Array<ObjectHandle> removals;
    Array<ObjectHandle> discards;
};

// 지금 versions를 읽어 계획을 만든다(아무것도 바꾸지 않는다).
Result<void> ScriptSourcePlanVersions(AssetImportContext& context, ObjectHandle asset, Guid id,
                                      ScriptSourceVersionPlan& plan) noexcept {
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    return ScriptSourceWith<PlumeScript>(
        context, asset, "reading the script versions",
        [&](PlumeScript& script) noexcept -> Result<void> {
            for (usize index = 0; index < script.versions.Size(); ++index) {
                const ObjectHandle handle = script.versions[index];
                bool same = false;
                if (plan.kept.IsNull() && !handle.IsNull()) {
                    auto version = registry.Resolve<PlumeScriptVersion>(access, handle);
                    auto pointer = version ? version.Value().Get()
                                           : Result<PlumeScriptVersion*>::Failure(version.Error());
                    same = pointer && pointer.Value()->version.id == id;
                }

                if (same) {
                    plan.kept = handle;
                    continue;
                }

                if (auto pushed = plan.removals.TryPushBack(handle); !pushed) {
                    return pushed;
                }
            }

            for (const ObjectHandle handle : plan.removals) {
                if (handle.IsNull() || handle == plan.kept) {
                    continue;
                }

                bool listed = false;
                for (const ObjectHandle discard : plan.discards) {
                    listed = listed || discard == handle;
                }

                auto outer = registry.GetOuter(access, handle);
                if (listed || !outer || !(outer.Value() == asset)) {
                    continue;
                }

                if (auto pushed = plan.discards.TryPushBack(handle); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
}

// 새 버전 하위 객체(이름 Version_<id 16진수>, version.id = id)를 만든다. 아직 versions에 넣지
// 않는다.
Result<ObjectHandle> ScriptSourceNewVersion(AssetImportContext& context, ObjectHandle asset,
                                            Guid id) noexcept {
    ObjectRegistry& registry = context.Registry();
    StringBuilder<> name(registry.ObjectAllocator());
    // 이름이 이미 있으면(버전 객체의 id를 바꾼 경우·지우지 못한 옛 버전) _1·_2… 첫 빈 이름이다.
    for (uint32 attempt = 0;; ++attempt) {
        name.Clear();
        auto formatted = name.TryAppendFormat("{}{:016x}{:016x}", ScriptSourceVersionObjectPrefix,
                                              id.high, id.low);
        if (formatted && attempt != 0) {
            formatted = name.TryAppendFormat("_{}", attempt);
        }

        if (!formatted) {
            return Result<ObjectHandle>::Failure(formatted.Error());
        }

        auto taken = registry.IsNameTaken(context.Access(), asset, name.View());
        if (!taken) {
            (void)ScriptSourceStepFail(context, "checking the version object name", taken.Error());
            return Result<ObjectHandle>::Failure(taken.Error());
        }

        if (!taken.Value()) {
            break;
        }

        if (attempt == ScriptSourceVersionNameAttempts) {
            (void)ScriptSourceStepFail(context, "naming the version object",
                                       ErrorCode::AlreadyExists);
            return Result<ObjectHandle>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto made = registry.NewObject<PlumeScriptVersion>(
        context.Access(), GeneratedType<PlumeScriptVersion>::Id(), asset, name.View());
    if (!made) {
        (void)ScriptSourceStepFail(context, "creating the version object", made.Error());
        return Result<ObjectHandle>::Failure(made.Error());
    }

    return Result<ObjectHandle>::Success(made.Value().Handle());
}

// 버전 교체를 확정한다: removals를 떼고 새 버전을 넣고 exposedVersion·versioningEnabled를 둔 뒤
// discards를 지운다(역할도 이때 쓴다).
Result<void> ScriptSourceCommitVersions(AssetImportContext& context, ObjectHandle asset, Guid id,
                                        PlumeScriptRole role, const ScriptSourceVersionPlan& plan,
                                        ObjectHandle created) noexcept {
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    if (auto listed = ScriptSourceWith<PlumeScript>(
            context, asset, "updating the script versions",
            [&](PlumeScript& script) noexcept -> Result<void> {
                for (const ObjectHandle handle : plan.removals) {
                    if (auto removed =
                            registry.RemoveReference(access, asset, script.versions, handle);
                        !removed) {
                        return ScriptSourceStepFail(context, "removing an old version",
                                                    removed.Error());
                    }
                }

                if (!created.IsNull()) {
                    if (auto added = registry.AddReference(access, asset, script.versions, created);
                        !added) {
                        return ScriptSourceStepFail(context, "adding the version", added.Error());
                    }
                }

                script.role = role;
                script.exposedVersion = id;
                script.versioningEnabled = false;
                return Result<void>::Success();
            });
        !listed) {
        return listed;
    }

    // 확정 뒤라 에셋은 이미 새 버전만 가리킨다 — 지우지 못한 옛 객체는 경고로 알리고 가져오기는
    // 성공이다(다음 새 버전 이름은 _N으로 겹치지 않는다).
    for (const ObjectHandle handle : plan.discards) {
        if (auto discarded = registry.Discard(access, handle); !discarded) {
            Log::Warning(LogPlumeCook,
                         "Plume script source {Path}: an old version object could not be "
                         "discarded ({Error}); it stays unreferenced in the asset",
                         context.Sources()[0].path, ErrorCodeName(discarded.Error()));
        }
    }

    return Result<void>::Success();
}

// 실패한 가져오기가 새로 만든 버전 객체(없으면 null)를 지운다(지우지 못하면 영어 로그).
void ScriptSourceDiscardCreated(AssetImportContext& context, ObjectHandle created) noexcept {
    if (created.IsNull()) {
        return;
    }

    if (auto discarded = context.Registry().Discard(context.Access(), created); !discarded) {
        Log::Error(LogPlumeCook,
                   "Plume script source {Path}: the unfinished version could not be discarded "
                   "({Error})",
                   context.Sources()[0].path, ErrorCodeName(discarded.Error()));
    }
}

// 버전 단계다: 계획 → (새 버전) → 버전 칸 대입·Text·그래프 옮기기 → 에셋 칸 게시 → 확정(역할).
// 확정 전 실패는 새로 만든 버전만 지운다(옛 버전·에셋 칸은 그대로 — 원본 때문에 실패한
// 재가져오기는 에셋을 망가뜨리지 않는다). 확정(Registry 참조 연산) 자체의 실패도 새 버전을
// 지우지만 이미 게시한 에셋 칸과 이미 뗀 옛 참조는 남는다(06.12.13절 — 같은 원본을 다시
// 가져오면 바로잡힌다).
Result<void> ScriptSourceApplyVersion(AssetImportContext& context, ObjectHandle asset, Guid id,
                                      AssetId assetId, PlumeScriptRole role,
                                      Span<const reflection_text::TextAssignment> scriptAssignments,
                                      Span<const reflection_text::TextAssignment> assignments,
                                      Span<const ScriptSourceText> texts, uint64 dependencyDetail,
                                      Array<PlumeScriptVariable>& variables,
                                      Span<const PlumeScriptSourcePortDefault> portDefaults,
                                      nodegraph::GraphDocument& document,
                                      nodegraph::GraphDocumentLayout& layout) noexcept {
    ScriptSourceVersionPlan plan(context.Registry().ObjectAllocator());
    if (auto planned = ScriptSourcePlanVersions(context, asset, id, plan); !planned) {
        return planned;
    }

    ObjectHandle created{};
    ObjectHandle target = plan.kept;
    if (target.IsNull()) {
        auto made = ScriptSourceNewVersion(context, asset, id);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        created = made.Value();
        target = created;
    }

    auto applied = ScriptSourceAssign(context, target, assignments);
    if (applied) {
        applied = ScriptSourceWith<PlumeScriptVersion>(
            context, target, "writing the version",
            [&](PlumeScriptVersion& value) noexcept -> Result<void> {
                value.version.id = id;
                if (auto written =
                        ScriptSourceWriteTexts(context, value, assetId, texts, dependencyDetail);
                    !written) {
                    return written;
                }

                value.variables = Move(variables);
                value.graph = Move(document);
                value.graphLayout = Move(layout);
                return Result<void>::Success();
            });
    }

    // 포트 기본값은 그래프를 쓴 뒤다(테이블 진단이 그 그래프를 본다 — 09.11.8절). 실패하면 이
    // 가져오기가 만든 포트 객체를 지운다(지운 옛 객체는 되살리지 않는다 — 제자리 갱신).
    Array<ObjectHandle> createdPorts(context.Registry().ObjectAllocator());
    bool portsApplied = false;
    if (applied) {
        portsApplied = true;
        applied = PlumeScriptSourceApplyPortDefaults(context, target, portDefaults, createdPorts);
    }

    // 에셋 칸 대입은 버전 쓰기까지 성공한 뒤에 게시한다(실패한 재가져오기가 에셋 칸을 바꾸지
    // 않는다).
    if (applied) {
        applied = ScriptSourceAssign(context, asset, scriptAssignments);
    }

    if (!applied) {
        // 포트 차례에 들어간 뒤의 실패만 테이블을 비운다(그 앞 실패는 옛 테이블·객체가 그대로다).
        if (portsApplied) {
            PlumeScriptSourceDiscardPorts(context, target, createdPorts.View());
        }

        ScriptSourceDiscardCreated(context, created);
        return applied;
    }

    // 확정(참조 연산) 실패는 새 버전을 지운다(게시한 에셋 칸·뗀 참조는 남는다 — 06.12.13
    // 재가져오기 차례).
    auto committed = ScriptSourceCommitVersions(context, asset, id, role, plan, created);
    if (!committed) {
        ScriptSourceDiscardCreated(context, created);
    }

    return committed;
}

Result<void> ScriptSourceImport(AssetImportContext& context) noexcept {
    ObjectRegistry& registry = context.Registry();
    NamePool* names = registry.Names();
    if (context.Sources().Size() != 1) {
        Log::Error(LogPlumeCook, "Plume script source import needs exactly one source, got {Count}",
                   context.Sources().Size());
        return context.Fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
    }

    if (names == nullptr) {
        return ScriptSourceStepFail(context, "finding the registry name pool",
                                    ErrorCode::InvalidArgument);
    }

    Allocator& allocator = registry.ObjectAllocator();
    const Span<const uint8> bytes = context.Sources()[0].bytes;
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    JsonDocument json(allocator);
    JsonReadOptions options;
    options.syntax = JsonSyntax::Json5;
    const JsonError parsed = json.Parse(text, options);
    if (!parsed.Succeeded()) {
        if (parsed.code == JsonErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Log::Error(LogPlumeCook,
                   "Plume script source {Path} line {Line} column {Column}: {Message}",
                   context.Sources()[0].path, parsed.position.line, parsed.position.column,
                   JsonErrorMessage(parsed.code, JsonSyntax::Json5));
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    // 모양 검사다(쓰기 전에 모두 본다).
    const JsonValue root = json.Root();
    if (!root.IsObject()) {
        return ScriptSourceFail(context, "the top level is not an object");
    }

    if (!ScriptSourceKnownKeys(root, Span<const StringView>(ScriptSourceTopKeys))) {
        return ScriptSourceFail(context, "the top level has an unknown key");
    }

    const JsonValue format = root.Find("format");
    const JsonValue formatVersion = root.Find("formatVersion");
    auto versionNumber = formatVersion.IsNumber()
                             ? formatVersion.TryGetUInt64()
                             : Result<uint64>::Failure(ErrorCode::InvalidArgument);
    if (!format.IsString() || !(format.GetString() == PlumeScriptSourceFormat) || !versionNumber ||
        versionNumber.Value() != PlumeScriptSourceFormatVersion) {
        return ScriptSourceFail(context, "format must be rocks.plume-script-source version 1");
    }

    const JsonValue properties = root.Find("properties");
    const JsonValue version = root.Find("version");
    const JsonValue graph = root.Find("graph");
    if ((properties.IsValid() && !properties.IsObject()) || !version.IsObject() ||
        !graph.IsObject()) {
        return ScriptSourceFail(
            context, "properties and version must be objects and graph a graph document");
    }

    if (!ScriptSourceKnownKeys(version, Span<const StringView>(ScriptSourceVersionKeys))) {
        return ScriptSourceFail(context, "version has an unknown key");
    }

    const JsonValue versionId = version.Find("id");
    const JsonValue versionProperties = version.Find("properties");
    if (versionProperties.IsValid() && !versionProperties.IsObject()) {
        return ScriptSourceFail(context, "version.properties must be an object");
    }

    auto id = versionId.IsString() ? TryParseGuid(versionId.GetString())
                                   : Result<Guid>::Failure(ErrorCode::InvalidArgument);
    if (!id || id.Value() == Guid{}) {
        return ScriptSourceFail(context, "version.id must be a non-zero guid");
    }

    // 속성 칸을 나눈다(쓸 수 없는 칸·값 종류를 쓰기 전에 모두 검사한다).
    Array<reflection_text::TextAssignment> scriptAssignments(allocator);
    Array<reflection_text::TextAssignment> versionAssignments(allocator);
    Array<ScriptSourceText> texts(allocator);
    const uint64 scriptCount = properties.IsValid() ? properties.Size() : 0;
    ScriptSourceRole sourceRole;
    if (properties.IsValid()) {
        if (auto split = ScriptSourceSplit(context, properties, 1, ScriptSourceScriptReserved,
                                           false, &sourceRole, scriptAssignments, texts);
            !split) {
            return split;
        }
    }

    if (versionProperties.IsValid()) {
        if (auto split = ScriptSourceSplit(context, versionProperties, scriptCount + 1,
                                           ScriptSourceVersionReserved, true, nullptr,
                                           versionAssignments, texts);
            !split) {
            return split;
        }
    }

    // 의존 설명 Text 실패의 detail은 첫 moduleDependencies 키 번호다(없으면 0 — 지금 값의 의존).
    uint64 dependencyDetail = 0;
    for (const reflection_text::TextAssignment& assignment : versionAssignments) {
        if (EqualsIgnoringAsciiCase(ScriptSourceHead(assignment.path),
                                    ScriptSourceDependencyField)) {
            dependencyDetail = assignment.sourceIndex + 1ull;
            break;
        }
    }

    const AssetId assetId = context.MemberAsset(context.GroupIndex());
    if (assetId.IsNull()) {
        return ScriptSourceStepFail(context, "finding the output asset id",
                                    ErrorCode::InvalidArgument);
    }

    // Output의 실패 진단은 서비스가 남긴다(덮어쓰지 않는다).
    auto output = context.Output(StringView(), GeneratedType<PlumeScript>::Id());
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    // 재가져오기는 기존 에셋을 제자리 갱신하므로 원본에 없는 칸은 지금 값을 둔다(임포터 공통 계약).
    // 에셋 칸 대입은 여기서 검증만 하고 모든 검사가 끝난 뒤에 게시한다.
    const ObjectHandle asset = output.Value();
    if (auto prepared = ScriptSourceAssign(context, asset, scriptAssignments.View(), false);
        !prepared) {
        return prepared;
    }

    PlumeScriptRole role = sourceRole.value;
    if (!sourceRole.given) {
        if (auto read = ScriptSourceWith<PlumeScript>(context, asset, "reading the script role",
                                                      [&](PlumeScript& script) noexcept {
                                                          role = script.role;
                                                          return Result<void>::Success();
                                                      });
            !read) {
            return read;
        }
    }

    // 그래프·변수를 임시 값으로 읽고 모든 검사를 마친 뒤에야 버전을 바꾼다.
    Array<PlumeScriptVariable> variables(allocator);
    if (auto read =
            ScriptSourceReadVariables(context, *names, version.Find("variables"), variables);
        !read) {
        return read;
    }

    // 포트 기본값 detail은 앞 대입 번호 뒤다(09.11.8절).
    const uint64 versionCount = versionProperties.IsValid() ? versionProperties.Size() : 0;
    Array<PlumeScriptSourcePortDefault> portDefaults(allocator);
    if (auto read = PlumeScriptSourceReadPortDefaults(context, version.Find("portDefaults"),
                                                      scriptCount + versionCount + 1, portDefaults);
        !read) {
        return read;
    }

    nodegraph::GraphDocument document(allocator);
    nodegraph::GraphDocumentLayout layout(allocator);
    if (auto read = ScriptSourceGraph(context, *names, graph, role, document, layout); !read) {
        return read;
    }

    return ScriptSourceApplyVersion(context, asset, id.Value(), assetId, role,
                                    scriptAssignments.View(), versionAssignments.View(),
                                    texts.View(), dependencyDetail, variables, portDefaults.View(),
                                    document, layout);
}

#endif

} // namespace

PlumeScriptSourceImporter::PlumeScriptSourceImporter() noexcept {
    info_.id = ScriptSourceImporterId;
    info_.name = PlumeScriptSourceImporterName;
    info_.version = PlumeScriptSourceImporterVersion;
    info_.outputType = GeneratedType<PlumeScript>::Id();
    info_.extensions = Span<const StringView>(ScriptSourceExtensions);
}

Result<void> PlumeScriptSourceImporter::Import(AssetImportContext& context) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    return ScriptSourceImport(context);
#else
    Log::Error(LogPlumeCook, "Plume script source {Path} needs editor data to import",
               context.Sources().IsEmpty() ? StringView() : context.Sources()[0].path);
    return context.Fail(AssetDiagnosticCode::None, ErrorCode::Unsupported, 0);
#endif
}

Result<void> RegisterPlumeScriptSourceImporter(void* state, AssetImporterTable& table,
                                               Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = table.Register(*static_cast<PlumeScriptSourceImporter*>(state));
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks
