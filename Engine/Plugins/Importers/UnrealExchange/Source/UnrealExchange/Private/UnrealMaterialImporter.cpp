#include "ExchangeImporterCommon.h"
#include "ExchangeJsonRead.h"

#include <AssetCooker/CookProcessor.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <UnrealExchange/ExchangeMaterialGraph.h>
#include <UnrealExchange/ExchangeMaterialSettings.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealMaterialImporter.h>

// 교환 머티리얼 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b2).

namespace rocks {

namespace unreal_material_import {

// 임포터 id·버전이다(8.7절 14번 UX4b1b2 1).
constexpr Guid ImporterId{0x6a4f1c3e2b7d4e95ull, 0x9c18d3a07b5e41f2ull};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
constexpr StringView PreviewMeshKey = "PreviewMesh";
constexpr StringView ObjectPathKey = "objectPath";

// 임포트 문맥으로 의존을 여는 쪽이다(참조 동기화 — 대표 객체의 패키지를 준다, MaterialCook 파일
// 임포터와 같은 일). 처음 열지 못한 참조를 남긴다.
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

            if (missing == AssetId{}) {
                missing = id;
            }

            return opened;
        }

        return context_.Registry().GetOutermost(context_.Access(), opened.Value());
    }

    AssetId missing{};

private:
    AssetImportContext& context_;
};

Result<void> Fail(AssetImportContext& context, AssetDiagnosticCode code, ErrorCode error,
                  uint64 detail) noexcept {
    return code == AssetDiagnosticCode::None ? Result<void>::Failure(error)
                                             : context.Fail(code, error, detail);
}

Result<void> ForwardWarnings(AssetImportContext& context,
                             Span<const ExchangeSettingWarning> warnings) noexcept {
    for (const ExchangeSettingWarning& warning : warnings) {
        if (auto warned = context.Warn(warning.code, warning.detail); !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

// 머티리얼 스키마 진단이다(MaterialCook 파일 임포터와 같다 — 오류가 있으면 InvalidSource, 경고는
// MaterialTranslationWarning).
Result<void> ValidateSchema(AssetImportContext& context, const MaterialCookCatalog& catalog,
                            const Material& material) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    const nodegraph::GraphSchema* schema = catalog.Registry().FindSchema(material.graph.domain);
    if (schema == nullptr) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    nodegraph::GraphDiagnosticList diagnostics(allocator);
    const nodegraph::GraphReadView view(material.graph, catalog.Registry());
    if (auto validated = schema->Validate(view, diagnostics); !validated) {
        return validated;
    }

    // 첫 오류의 진단 코드를 detail로 둔다. info는 남기지 않는다.
    bool failed = false;
    uint64 firstError = 0;
    for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
        if (item.severity == nodegraph::GraphDiagnosticSeverity::Error) {
            firstError = failed ? firstError : item.code;
            failed = true;
        } else if (item.severity == nodegraph::GraphDiagnosticSeverity::Warning) {
            if (auto warned =
                    context.Warn(AssetDiagnosticCode::MaterialTranslationWarning, item.code);
                !warned) {
                return warned;
            }
        }
    }

    return failed ? context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                                 firstError)
                  : Result<void>::Success();
}

} // namespace unreal_material_import

UnrealMaterialImporter::UnrealMaterialImporter() noexcept {
    using namespace unreal_material_import;
    info_.id = ImporterId;
    info_.name = UnrealMaterialImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<Material>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealMaterialImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_material_import;
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read =
            exchange_detail::ReadImportDocument(context, ExchangeClass::Material, asset, options);
        !read) {
        return read;
    }

    // 4·5. blob 원본(10.6절 6번 공통 — 머티리얼 문서는 blob을 쓰지 않지만 같은 검사를 한다).
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 설정 번역(UX4b1a).
    material::MaterialTraitsDesc traits;
    material::VertexInputUsage usage(allocator);
    MaterialPreviewSettings preview;
    Array<ExchangeSettingWarning> warnings(allocator);
    ExchangeMaterialFailure failure;
    ExchangeMaterialSettingsInput settings;
    settings.asset = &asset;
    settings.substrate = options->substrate;
    settings.registry = &registry;
    settings.access = context.Access();
    if (auto translated =
            TranslateExchangeMaterialSettings(settings, traits, usage, preview, warnings, failure);
        !translated) {
        (void)ForwardWarnings(context, warnings.View());
        return Fail(context, failure.code, translated.Error(), failure.detail);
    }

    // 미리보기 메시 참조(UX4b1b2 4 — 대상이 없으면 비우고 경고, Soft 참조라 순서 간선이 없다).
    const JsonValue previewMesh = exchange_detail::Member(
        exchange_detail::Member(asset.settings, PreviewMeshKey), ObjectPathKey);
    if (previewMesh.IsString()) {
        const AssetId* id = options->references.Find(previewMesh.GetString());
        preview.mesh.assetId = id != nullptr ? *id : AssetId{};
        if (id == nullptr) {
            if (auto warned = context.Warn(AssetDiagnosticCode::MissingUnrealDependency, 0);
                !warned) {
                return warned;
            }
        }
    }

    // 그래프 번역(UX4b1b1 — 등록부는 쿠킹과 같은 구성).
    MaterialCookCatalog catalog(allocator, *names);
    if (auto ready = catalog.Initialize(); !ready) {
        return ready;
    }

    nodegraph::GraphDocument document(allocator);
    nodegraph::GraphDocumentLayout layout(allocator);
    ExchangeMaterialGraphInput graph;
    graph.asset = &asset;
    graph.traits = &traits;
    graph.nodeTypes = &catalog.Registry();
    graph.catalog = &catalog.Catalog();
    graph.registry = &registry;
    graph.access = context.Access();
    graph.references = &options->references;
    graph.allocator = &allocator;
    if (auto translated =
            TranslateExchangeMaterialGraph(graph, document, layout, warnings, failure);
        !translated) {
        // 실패 앞의 경고(번역 못 한 노드 목록 등)도 남긴다.
        (void)ForwardWarnings(context, warnings.View());
        return Fail(context, failure.code, translated.Error(), failure.detail);
    }

    if (auto forwarded = ForwardWarnings(context, warnings.View()); !forwarded) {
        return forwarded;
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    {
        auto borrowed = registry.ResolveForWrite<Material>(context.Access(), output.Value());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        Material& material = *pointer.Value();
        material.traits = traits;
        material.usage = rocks::Move(usage);
        material.preview = preview;
        material.graph = rocks::Move(document);
        material.layout = rocks::Move(layout);
        if (auto validated = ValidateSchema(context, catalog, material); !validated) {
            return validated;
        }
    }

    // 참조 필드 동기화(쓰기 borrow를 놓은 뒤 — 동기화가 참조를 쓴다).
    ImportDependencyOpener opener(context);
    const MaterialCookGatherContext gather{&registry, context.Access(), &opener};
    bool changed = false;
    if (auto synced = SyncMaterialReferences(gather, output.Value(), changed); !synced) {
        return synced;
    }

    if (!(opener.missing == AssetId{})) {
        return context.Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
