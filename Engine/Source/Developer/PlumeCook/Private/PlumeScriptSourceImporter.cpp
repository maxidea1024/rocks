#include "PlumeCookLog.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Plume/PlumeScript.generated.h>
#include <PlumeCook/PlumeScriptSourceImporter.h>

#if ROCKS_WITH_EDITOR_DATA

#include <ContentHashing/DeriveGuid.h>
#include <Core/Guid.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <Localization/CodeTextId.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphText.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumeSchemaCatalog.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>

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
constexpr StringView ScriptSourceVersionKeys[] = {"id", "properties"};
// 속성 칸에서 쓸 수 없는 PlumeScript 칸이다(첫 경로 조각 — 대소문자 무시). 버전 목록·노출 버전은
// 임포터가 정하고, 즉시 상수는 단계 스크립트 칸이다.
constexpr StringView ScriptSourceReservedScript[] = {"versions", "exposedVersion",
                                                     "versioningEnabled", "liveConstants"};
// 버전 속성 칸에서 쓸 수 없는 PlumeScriptVersion 칸이다. 그래프·배치는 "graph" 칸이, 버전 id는
// "version.id"가 정한다(version.major·minor는 받는다).
constexpr StringView ScriptSourceReservedVersion[] = {"graph", "graphLayout"};
constexpr StringView ScriptSourceVersionIdPath = "version.id";
// Text 칸이다(PlumeScriptVersion의 Text 필드 전부 — 결정적 id의 Localized로 둔다).
constexpr StringView ScriptSourceTextFields[] = {"category", "description", "keywords",
                                                 "changeNote"};
// 버전 하위 객체 이름이다(옛 버전을 Discard한 뒤 만들므로 이름이 겹치지 않는다).
constexpr StringView ScriptSourceVersionObjectName = "Version";

bool ScriptSourceEqualsIgnoreCase(StringView left, StringView right) noexcept {
    if (left.ByteCount() != right.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < left.ByteCount(); ++index) {
        char a = left.Data()[index];
        char b = right.Data()[index];
        a = a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a;
        b = b >= 'A' && b <= 'Z' ? static_cast<char>(b - 'A' + 'a') : b;
        if (a != b) {
            return false;
        }
    }

    return true;
}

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
        if (ScriptSourceEqualsIgnoreCase(value, item)) {
            return true;
        }
    }

    return false;
}

bool ScriptSourceScriptReserved(StringView path) noexcept {
    return ScriptSourceInList(ScriptSourceHead(path),
                              Span<const StringView>(ScriptSourceReservedScript));
}

// 버전 칸 path가 쓸 수 없는 칸인가(graph·graphLayout 아래 전부, version.id — 대소문자 무시).
bool ScriptSourceVersionReserved(StringView path) noexcept {
    return ScriptSourceInList(ScriptSourceHead(path),
                              Span<const StringView>(ScriptSourceReservedVersion)) ||
           ScriptSourceEqualsIgnoreCase(path, ScriptSourceVersionIdPath);
}

// path가 Text 칸이면 그 필드 이름(정해진 철자)이다. 아니면 빈 값이다.
StringView ScriptSourceTextField(StringView path) noexcept {
    for (const StringView field : ScriptSourceTextFields) {
        if (ScriptSourceEqualsIgnoreCase(path, field)) {
            return field;
        }
    }

    return StringView();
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

// T 객체를 쓰기로 빌려 fn(T&)를 부른다(fn은 Result<void>를 돌려준다).
template <class T, class Fn>
Result<void> ScriptSourceWith(AssetImportContext& context, ObjectHandle handle, Fn&& fn) noexcept {
    auto borrowed = context.Registry().ResolveForWrite<T>(context.Access(), handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return fn(*pointer.Value());
}

// 원본 Text 칸 하나다(정해진 철자의 필드 이름·원문·detail 번호).
struct ScriptSourceText {
    StringView field;
    StringView source;
    uint64 detail = 0;
};

// object(속성 칸)를 대입 목록과 Text 칸 목록으로 나눈다. reserved는 쓸 수 없는 칸 판정이고
// textFields가 거짓이면 Text 칸을 따로 다루지 않는다. firstDetail은 첫 키의 detail 번호다.
Result<void> ScriptSourceSplit(AssetImportContext& context, const JsonValue& object,
                               uint64 firstDetail, bool (*reserved)(StringView) noexcept,
                               bool textFields, Array<reflection_text::TextAssignment>& assignments,
                               Array<ScriptSourceText>& texts) noexcept {
    for (usize index = 0; index < object.Size(); ++index) {
        const StringView path = object.KeyAt(index);
        const uint64 detail = firstDetail + index;
        if (reserved(path)) {
            return ScriptSourceFail(context, "a property is reserved", detail);
        }

        const StringView field = textFields ? ScriptSourceTextField(path) : StringView();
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

// assignments를 object에 대입한다(진단의 sourceIndex + 1이 detail이다).
Result<void> ScriptSourceAssign(AssetImportContext& context, ObjectHandle object,
                                Span<const reflection_text::TextAssignment> assignments) noexcept {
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

    if (auto published = prepared.Value().Publish(); !published) {
        return Result<void>::Failure(published.Error());
    }

    return Result<void>::Success();
}

// Text 칸을 버전 객체에 쓴다(id = DeriveGuid(도메인, [에셋 id, "", 필드 경로]), revision = 원문
// 파생 값 — Localization 6.4절).
Result<void> ScriptSourceWriteTexts(AssetImportContext& context, ObjectHandle version,
                                    AssetId asset, Span<const ScriptSourceText> texts) noexcept {
    if (texts.IsEmpty()) {
        return Result<void>::Success();
    }

    const GuidByteArray assetBytes = GuidBytes(asset.value);
    return ScriptSourceWith<PlumeScriptVersion>(
        context, version, [&](PlumeScriptVersion& value) noexcept -> Result<void> {
            for (const ScriptSourceText& text : texts) {
                const Span<const uint8> parts[] = {
                    assetBytes.View(), Span<const uint8>(),
                    Span<const uint8>(reinterpret_cast<const uint8*>(text.field.Data()),
                                      text.field.ByteCount())};
                const TextId id =
                    DeriveGuid(PlumeScriptSourceTextDomain, Span<const Span<const uint8>>(parts));
                auto made = Text::Localized(id, CodeTextSourceRevision(text.source), text.source);
                if (!made) {
                    if (made.Error() == ErrorCode::OutOfMemory) {
                        return Result<void>::Failure(made.Error());
                    }

                    return ScriptSourceFail(context, "a text property value is not valid text",
                                            text.detail);
                }

                Text* target = text.field == "category"      ? &value.category
                               : text.field == "description" ? &value.description
                               : text.field == "keywords"    ? &value.keywords
                                                             : &value.changeNote;
                *target = Move(made.Value());
            }

            return Result<void>::Success();
        });
}

// 버전 하위 객체를 정한다: 같은 id 버전이 있으면 그것을 두고 나머지를 떼어 버린다. 없으면 모두
// 떼어 버리고 기본값에서 새로 만든다. 끝나면 versions는 그 하나, exposedVersion은 id,
// versioningEnabled는 거짓이다.
Result<ObjectHandle> ScriptSourceVersion(AssetImportContext& context, ObjectHandle asset,
                                         Guid id) noexcept {
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    ObjectHandle kept{};
    Array<ObjectHandle> stale(registry.ObjectAllocator());
    auto listed = ScriptSourceWith<PlumeScript>(
        context, asset, [&](PlumeScript& script) noexcept -> Result<void> {
            for (usize index = 0; index < script.versions.Size(); ++index) {
                const ObjectHandle handle = script.versions[index];
                bool same = false;
                if (kept.IsNull() && !handle.IsNull()) {
                    auto version = registry.Resolve<PlumeScriptVersion>(access, handle);
                    if (version) {
                        auto pointer = version.Value().Get();
                        same = pointer && pointer.Value()->version.id == id;
                    }
                }

                if (same) {
                    kept = handle;
                } else if (auto pushed = stale.TryPushBack(handle); !pushed) {
                    return pushed;
                }
            }

            for (const ObjectHandle handle : stale) {
                if (auto removed = registry.RemoveReference(access, asset, script.versions, handle);
                    !removed) {
                    return removed;
                }
            }

            script.exposedVersion = id;
            script.versioningEnabled = false;
            return Result<void>::Success();
        });
    if (!listed) {
        return Result<ObjectHandle>::Failure(listed.Error());
    }

    for (const ObjectHandle handle : stale) {
        if (handle.IsNull()) {
            continue;
        }

        if (auto discarded = registry.Discard(access, handle); !discarded) {
            return Result<ObjectHandle>::Failure(discarded.Error());
        }
    }

    if (!kept.IsNull()) {
        return Result<ObjectHandle>::Success(kept);
    }

    auto made = registry.NewObject<PlumeScriptVersion>(
        access, GeneratedType<PlumeScriptVersion>::Id(), asset, ScriptSourceVersionObjectName);
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    const ObjectHandle version = made.Value().Handle();
    auto set = ScriptSourceWith<PlumeScriptVersion>(
        context, version, [&](PlumeScriptVersion& value) noexcept -> Result<void> {
            value.version.id = id;
            return Result<void>::Success();
        });
    if (!set) {
        return Result<ObjectHandle>::Failure(set.Error());
    }

    auto added = ScriptSourceWith<PlumeScript>(
        context, asset, [&](PlumeScript& script) noexcept -> Result<void> {
            return registry.AddReference(access, asset, script.versions, version);
        });
    if (!added) {
        return Result<ObjectHandle>::Failure(added.Error());
    }

    return Result<ObjectHandle>::Success(version);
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

// 원본 graph 칸을 버전의 그래프·배치로 읽고(정규 순서로 맞춘다) 공통 불변식·PlumeSchema로 검증한 뒤
// 종류·역할을 검사한다(오류 진단이 있으면 InvalidSource — 경고는 Log만).
Result<void> ScriptSourceReadGraph(AssetImportContext& context,
                                   const nodegraph::NodeTypeRegistry& types, const JsonValue& graph,
                                   ObjectHandle version, PlumeScriptRole role) noexcept {
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();
    NamePool& names = types.Names();
    return ScriptSourceWith<PlumeScriptVersion>(
        context, version, [&](PlumeScriptVersion& value) noexcept -> Result<void> {
            nodegraph::GraphTextContext textContext(allocator, names, registry, context.Access());
            nodegraph::GraphTextDiagnostics textDiagnostics(allocator);
            if (auto read = nodegraph::ReadGraphDocumentJsonValue(
                    textContext, graph, value.graph, value.graphLayout, textDiagnostics);
                !read) {
                if (read.Error() != ErrorCode::InvalidArgument) {
                    return read;
                }

                for (const nodegraph::GraphTextDiagnostic& item : textDiagnostics.items) {
                    Log::Error(LogPlumeCook,
                               "Plume script source {Path} graph line {Line} column {Column}: "
                               "{Message}",
                               context.Sources()[0].path, item.line, item.column,
                               item.message.View());
                }

                return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                                    0);
            }

            nodegraph::GraphViolationList violations(allocator);
            nodegraph::GraphDiagnosticList diagnostics(allocator);
            if (auto valid = nodegraph::ValidateGraphDocument(value.graph, &value.graphLayout,
                                                              types, allocator, violations);
                !valid) {
                if (valid.Error() != ErrorCode::InvalidArgument) {
                    return valid;
                }

                if (auto appended =
                        nodegraph::AppendViolationDiagnostics(violations, Guid{}, diagnostics);
                    !appended) {
                    return appended;
                }
            }

            const nodegraph::GraphSchema* schema = types.FindSchema(value.graph.domain);
            if (schema == nullptr) {
                return ScriptSourceFail(context, "the graph domain is not Plume");
            }

            if (diagnostics.items.IsEmpty()) {
                const nodegraph::GraphReadView view(value.graph, types);
                if (auto validated = schema->Validate(view, diagnostics); !validated) {
                    return validated;
                }
            }

            if (ScriptSourceLogDiagnostics(context, diagnostics)) {
                return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                                    0);
            }

            if (auto known = ScriptSourceCheckTypes(context, value.graph, types); !known) {
                return known;
            }

            return ScriptSourceCheckRole(context, value.graph, types, role);
        });
}

// 그래프 단계다: 노드 등록표와 Plume schema를 이 호출 동안 등록하고 읽기·검증·역할 검사를 한다.
Result<void> ScriptSourceGraph(AssetImportContext& context, NamePool& names, const JsonValue& graph,
                               ObjectHandle version, PlumeScriptRole role) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    nodegraph::NodeTypeRegistry types(allocator, names);
    if (auto initialized = types.Initialize(); !initialized) {
        return initialized;
    }

    PlumeSchemaCatalog catalog(allocator);
    if (auto registered = catalog.Register(types, ModuleLease()); !registered) {
        return registered;
    }

    auto result = ScriptSourceReadGraph(context, types, graph, version, role);
    auto unregistered = catalog.Unregister(types);
    if (!result) {
        return result;
    }

    return unregistered;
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
    ObjectRegistry& registry = context.Registry();
    NamePool* names = registry.Names();
    if (names == nullptr || context.Sources().Size() != 1) {
        return context.Fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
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
    if (!format.IsString() || !(format.GetString() == PlumeScriptSourceFormat) ||
        !formatVersion.IsNumber() || !(formatVersion.RawNumber() == StringView("1"))) {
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
    if (properties.IsValid()) {
        if (auto split = ScriptSourceSplit(context, properties, 1, ScriptSourceScriptReserved,
                                           false, scriptAssignments, texts);
            !split) {
            return split;
        }
    }

    if (versionProperties.IsValid()) {
        if (auto split =
                ScriptSourceSplit(context, versionProperties, scriptCount + 1,
                                  ScriptSourceVersionReserved, true, versionAssignments, texts);
            !split) {
            return split;
        }
    }

    const AssetId assetId = context.MemberAsset(context.GroupIndex());
    if (assetId.IsNull()) {
        Log::Error(LogPlumeCook, "Plume script source {Path}: the import has no output asset id",
                   context.Sources()[0].path);
        return context.Fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
    }

    // Output의 실패 진단은 서비스가 남긴다(덮어쓰지 않는다).
    auto output = context.Output(StringView(), GeneratedType<PlumeScript>::Id());
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    // 재임포트는 기존 에셋을 제자리 갱신하므로 원본에 없는 칸은 지금 값을 둔다(임포터 공통 계약).
    const ObjectHandle asset = output.Value();
    if (auto assigned = ScriptSourceAssign(context, asset, scriptAssignments.View()); !assigned) {
        return assigned;
    }

    auto versionHandle = ScriptSourceVersion(context, asset, id.Value());
    if (!versionHandle) {
        return Result<void>::Failure(versionHandle.Error());
    }

    if (auto assigned =
            ScriptSourceAssign(context, versionHandle.Value(), versionAssignments.View());
        !assigned) {
        return assigned;
    }

    if (auto written =
            ScriptSourceWriteTexts(context, versionHandle.Value(), assetId, texts.View());
        !written) {
        return written;
    }

    PlumeScriptRole role = PlumeScriptRole::Module;
    if (auto read = ScriptSourceWith<PlumeScript>(context, asset,
                                                  [&](PlumeScript& script) noexcept {
                                                      role = script.role;
                                                      return Result<void>::Success();
                                                  });
        !read) {
        return read;
    }

    return ScriptSourceGraph(context, *names, graph, versionHandle.Value(), role);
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
