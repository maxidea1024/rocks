#include "MaterialCookLog.h"

#include <AssetCooker/CookProcessor.h>
#include <Core/Text/Json.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialSourceImporter.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraphTools/GraphText.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>

// 머티리얼 텍스트 원본 임포터다(Docs/Design/MaterialSystem 4.7절 EC4a).
namespace rocks {

namespace {

constexpr Guid MaterialSourceImporterId{0x6d1f3a9c2b8e4f07ull, 0xa4c95e1d70b3826full};
constexpr StringView MaterialSourceExtensions[] = {"rmaterial"};
// 속성 칸에서 쓸 수 없는 Material 칸이다(첫 경로 조각 — 대소문자 무시). 그래프·배치는 "graph"
// 칸이, 참조 필드는 동기화가, 쿠킹 칸은 쿠커가 채운다.
constexpr StringView ReservedProperties[] = {"graph",
                                             "layout",
                                             "parameters",
                                             "artifacts",
                                             "formatArtifacts",
                                             "referencedTextures",
                                             "parameterCollections"};

bool EqualsAsciiIgnoreCase(StringView left, StringView right) noexcept {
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

// 경로의 첫 조각(`.`·`[` 앞)이 예약 칸인가.
bool IsReserved(StringView path) noexcept {
    usize cut = 0;
    while (cut < path.ByteCount() && path.Data()[cut] != '.' && path.Data()[cut] != '[') {
        ++cut;
    }

    const StringView head(path.Data(), cut);
    for (StringView reserved : ReservedProperties) {
        if (EqualsAsciiIgnoreCase(head, reserved)) {
            return true;
        }
    }

    return false;
}

// 속성 값의 대입 텍스트다(asset-set 값 표기 — 문자열은 그대로, 수는 원문 토큰, 불은 true/false).
// 다른 종류면 빈 값과 false다.
bool ValueText(const JsonValue& value, StringView& out) noexcept {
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
Result<void> FailSource(AssetImportContext& context, StringView reason,
                        uint64 detail = 0) noexcept {
    Log::Error(LogMaterialCook, "Material source {Path} is invalid: {Reason}",
               context.Sources()[0].path, reason);
    return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, detail);
}

// 임포트 문맥으로 의존을 여는 쪽이다(참조 동기화 — 대표 객체의 패키지를 준다).
class ImportDependencyOpener final : public CookDependencyOpener {
public:
    explicit ImportDependencyOpener(AssetImportContext& context) noexcept : context_(context) {
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        auto opened = context_.OpenAsset(id);
        if (!opened) {
            if (failure != nullptr) {
                failure->code = AssetDiagnosticCode::MissingDependency;
                failure->related = id;
            }

            Log::Error(LogMaterialCook,
                       "Material source {Path} references {Asset} that cannot be opened ({Error})",
                       context_.Sources()[0].path, id, opened.Error());
            if (missing == AssetId{}) {
                missing = id;
            }

            return opened;
        }

        return context_.Registry().GetOutermost(context_.Access(), opened.Value());
    }

    // 처음 열지 못한 참조다(없으면 null — 참조 모으기는 못 연 참조를 건너뛰므로 임포터가 따로
    // 본다).
    AssetId missing{};

private:
    AssetImportContext& context_;
};

// 원본 graph 칸을 Material의 그래프·배치로 읽고 공통 불변식·머티리얼 스키마로 검증한다(오류
// 진단이 있으면 InvalidSource — 경고는 Log만).
Result<void> ReadGraph(AssetImportContext& context, const MaterialCookCatalog& catalog,
                       const JsonValue& graph, ObjectHandle asset) noexcept {
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();
    NamePool& names = catalog.Names();
    auto borrowed = registry.ResolveForWrite<Material>(context.Access(), asset);
    if (!borrowed) {
        return context.Fail(AssetDiagnosticCode::None, borrowed.Error(), 0);
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return context.Fail(AssetDiagnosticCode::None, pointer.Error(), 0);
    }

    Material& material = *pointer.Value();
    nodegraph::GraphTextContext textContext(allocator, names, registry, context.Access());
    nodegraph::GraphTextDiagnostics textDiagnostics(allocator);
    if (auto read = nodegraph::ReadGraphDocumentJsonValue(textContext, graph, material.graph,
                                                          material.layout, textDiagnostics);
        !read) {
        if (read.Error() != ErrorCode::InvalidArgument) {
            return read;
        }

        for (const nodegraph::GraphTextDiagnostic& item : textDiagnostics.items) {
            Log::Error(LogMaterialCook,
                       "Material source {Path} graph line {Line} column {Column}: {Message}",
                       context.Sources()[0].path, item.line, item.column, item.message.View());
        }

        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    // 공통 불변식과 머티리얼 스키마 검증이다(오류 진단이 있으면 실패 — 경고는 Log만).
    nodegraph::GraphViolationList violations(allocator);
    nodegraph::GraphDiagnosticList diagnostics(allocator);
    if (auto valid = nodegraph::ValidateGraphDocument(material.graph, &material.layout,
                                                      catalog.Registry(), allocator, violations);
        !valid) {
        if (valid.Error() != ErrorCode::InvalidArgument) {
            return valid;
        }

        if (auto appended = nodegraph::AppendViolationDiagnostics(violations, Guid{}, diagnostics);
            !appended) {
            return appended;
        }
    }

    const nodegraph::GraphSchema* schema = catalog.Registry().FindSchema(material.graph.domain);
    if (schema == nullptr) {
        return FailSource(context, "the graph domain is not Material");
    }

    if (diagnostics.items.IsEmpty()) {
        const nodegraph::GraphReadView view(material.graph, catalog.Registry());
        if (auto validated = schema->Validate(view, diagnostics); !validated) {
            return validated;
        }
    }

    bool failed = false;
    for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
        const bool error = item.severity == nodegraph::GraphDiagnosticSeverity::Error;
        failed = failed || error;
        if (error) {
            Log::Error(LogMaterialCook, "Material source {Path} graph node {Node}: {Message}",
                       context.Sources()[0].path, item.node, item.message.View());
        } else {
            Log::Warning(LogMaterialCook, "Material source {Path} graph node {Node}: {Message}",
                         context.Sources()[0].path, item.node, item.message.View());
        }
    }

    if (failed) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    return Result<void>::Success();
}

} // namespace

MaterialSourceImporter::MaterialSourceImporter() noexcept {
    info_.id = MaterialSourceImporterId;
    info_.name = MaterialSourceImporterName;
    info_.version = MaterialSourceImporterVersion;
    info_.outputType = GeneratedType<Material>::Id();
    info_.extensions = Span<const StringView>(MaterialSourceExtensions);
}

Result<void> MaterialSourceImporter::Import(AssetImportContext& context) noexcept {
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

        Log::Error(LogMaterialCook, "Material source {Path} line {Line} column {Column}: {Message}",
                   context.Sources()[0].path, parsed.position.line, parsed.position.column,
                   JsonErrorMessage(parsed.code, JsonSyntax::Json5));
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    // 최상위 키는 넷뿐이다.
    const JsonValue root = json.Root();
    if (!root.IsObject()) {
        return FailSource(context, "the top level is not an object");
    }

    static constexpr StringView Keys[] = {"format", "formatVersion", "properties", "graph"};
    for (usize index = 0; index < root.Size(); ++index) {
        bool known = false;
        for (StringView key : Keys) {
            known = known || root.KeyAt(index) == key;
        }

        if (!known) {
            return FailSource(context, "the top level has an unknown key");
        }
    }

    const JsonValue format = root.Find("format");
    const JsonValue version = root.Find("formatVersion");
    if (!format.IsString() || !(format.GetString() == MaterialSourceFormat) ||
        !version.IsNumber() || !(version.RawNumber() == StringView("1"))) {
        return FailSource(context, "format must be rocks.material-source version 1");
    }

    const JsonValue properties = root.Find("properties");
    const JsonValue graph = root.Find("graph");
    if ((properties.IsValid() && !properties.IsObject()) || !graph.IsObject()) {
        return FailSource(context, "properties must be an object and graph a graph document");
    }

    // Output의 실패 진단은 서비스가 남긴다(덮어쓰지 않는다).
    auto output = context.Output(StringView(), GeneratedType<Material>::Id());
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    const ObjectHandle asset = output.Value();
    // 속성 대입이다. 재임포트는 기존 에셋을 제자리 갱신하므로 원본에 없는 칸은 지금 값을
    // 둔다(임포터 공통 계약 — AssetImporter Output).
    if (properties.IsValid() && properties.Size() > 0) {
        Array<reflection_text::TextAssignment> assignments(allocator);
        if (auto reserved = assignments.TryReserve(properties.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < properties.Size(); ++index) {
            reflection_text::TextAssignment assignment;
            assignment.path = properties.KeyAt(index);
            assignment.sourceIndex = static_cast<uint32>(index);
            if (IsReserved(assignment.path) ||
                !ValueText(properties.ValueAt(index), assignment.value)) {
                return FailSource(context,
                                  "a property is reserved or its value is not a string, number "
                                  "or bool",
                                  index + 1);
            }

            (void)assignments.TryPushBack(assignment);
        }

        reflection_text::TextCodecOptions codec;
        reflection_text::TextDiagnostics diagnostics(allocator);
        auto prepared = reflection_text::PrepareAssignments(
            reflection_text::AssignmentTarget::Live(registry, context.Access(), asset),
            assignments.View(), codec, diagnostics);
        if (!prepared) {
            if (prepared.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(prepared.Error());
            }

            uint64 first = 0;
            if (diagnostics.Count() > 0) {
                const reflection_text::TextDiagnostic diagnostic = diagnostics.Get(0);
                first = diagnostic.source.sourceIndex + 1ull;
                Log::Error(LogMaterialCook, "Material source {Path} property {Property}: {Message}",
                           context.Sources()[0].path, diagnostic.path, diagnostic.message);
            }

            return FailSource(context, "a property assignment does not apply", first);
        }

        if (auto published = prepared.Value().Publish(); !published) {
            return Result<void>::Failure(published.Error());
        }
    }

    // 그래프다(원본 graph 칸 — rocks.graph-document).
    MaterialCookCatalog catalog(allocator, *names);
    if (auto ready = catalog.Initialize(); !ready) {
        return Result<void>::Failure(ready.Error());
    }

    if (auto read = ReadGraph(context, catalog, graph, asset); !read) {
        return read;
    }

    // 참조 필드 동기화다(그래프 쓰기 borrow를 놓은 뒤 — 동기화가 참조를 쓴다).
    ImportDependencyOpener opener(context);
    const MaterialCookGatherContext gather{&registry, context.Access(), &opener};
    bool changed = false;
    if (auto synced = SyncMaterialReferences(gather, asset, changed); !synced) {
        return synced;
    }

    // 그래프가 가리키는 에셋을 열 수 없으면 MissingDependency다(참조 모으기는 건너뛴다).
    if (!(opener.missing == AssetId{})) {
        return context.Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
    }

    return Result<void>::Success();
}

Result<void> RegisterMaterialSourceImporter(void* state, AssetImporterTable& table,
                                            Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = table.Register(*static_cast<MaterialSourceImporter*>(state));
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks
