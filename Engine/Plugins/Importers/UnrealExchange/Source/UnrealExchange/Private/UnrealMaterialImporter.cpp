#include "ExchangeImporterCommon.h"
#include "ExchangeJsonRead.h"
#include "ExchangeParameterOverrides.h"

#include <Core/Diagnostics/Log.h>

#include <Material/Material.generated.h>
#include <Material/EngineMaterialIds.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialImportDependencyOpener.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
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
// 물리 재질 설정 키와 Rocks 필드다(19.3절 1번).
constexpr StringView PhysMaterialKey = "PhysMaterial";
constexpr StringView PhysicalMaterialField = "physicalMaterial";
// 결과 태그와 값이다(8.9절 5번 — 결과 1·3번, 결과 2번 Baked는 UX6b2).
constexpr StringView MaterialResultTag = "UnrealExchange.MaterialResult";
constexpr StringView MaterialResultTranslated = "Translated";
constexpr StringView MaterialResultDefault = "Default";
// 교환 머티리얼 임포터의 로그 카테고리다(영어 문구).
inline constexpr LogCategory LogUnrealMaterialImport{"UnrealMaterialImport"};

// 결과 3번으로 바꾸는 번역 실패 코드다(8.9절 10번 UX6b1 1 — 그 밖의 Unsupported는 실패 그대로).
bool FallsBackToDefault(AssetDiagnosticCode code) noexcept {
    return code == AssetDiagnosticCode::UntranslatedMaterialNode ||
           code == AssetDiagnosticCode::ParameterKindConflict ||
           code == AssetDiagnosticCode::UnsupportedSetting ||
           code == AssetDiagnosticCode::SubstrateLimitExceeded ||
           code == AssetDiagnosticCode::MaterialTranslationFailed;
}
constexpr StringView ObjectPathKey = "objectPath";
// 덤프 노드의 함수 호출 칸이다(UX4b1b3b2 2).
constexpr StringView NodesKey = "nodes";
constexpr StringView ClassKey = "class";
constexpr StringView PropertiesKey = "properties";
constexpr StringView FunctionCallClass = "MaterialExpressionMaterialFunctionCall";
constexpr StringView MaterialFunctionKey = "MaterialFunction";

} // namespace unreal_material_import

namespace unreal_material_import {

// 번역 못 한 노드의 도달 판정 대상이다(8.7절 14번 UX4b1b4b 2 — 엔진 형식 정의마다, 품질 None).
// 판정이 필요할 때만 불린다.
Result<void> LoadReachTargets(void*, Array<material::MaterialTranslationTarget>& out) noexcept {
    Array<shader::ShaderFormatFacts> formats(out.GetAllocator());
    if (auto loaded = LoadMaterialCookFormats(out.GetAllocator(), formats); !loaded) {
        return loaded;
    }

    for (const shader::ShaderFormatFacts& facts : formats) {
        if (auto pushed = out.TryPushBack(
                MakeMaterialTranslationTarget(material::MaterialQualityLevel::None, facts));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 검증 번역이다(8.7절 14번 UX4b1b3b2 1): 원본을 모아 판정 대상마다 번역하고, 처음 오류의 진단
// 코드를 first에 둔다(오류가 없으면 0).
Result<void> ValidateTranslation(AssetImportContext& context, const MaterialCookCatalog& catalog,
                                 NamePool& names, const nodegraph::GraphDocument& document,
                                 const material::MaterialTraitsDesc& traits,
                                 uint64& first) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    first = 0;
    MaterialImportDependencyOpener opener(context);
    const MaterialCookGatherContext gather{&context.Registry(), context.Access(), &opener};
    MaterialCookSources sources(allocator);
    if (auto gathered = sources.Gather(gather, document); !gathered) {
        return gathered;
    }

    Array<material::MaterialTranslationTarget> targets(allocator);
    if (auto loaded = LoadReachTargets(nullptr, targets); !loaded) {
        return loaded;
    }

    for (const material::MaterialTranslationTarget& target : targets) {
        material::MaterialTranslationInput input{document, catalog.Catalog(), names, traits,
                                                 Guid{}};
        input.target = target;
        input.collections = sources.Collections();
        input.textures = sources.Textures();
        input.sources = &sources;
        material::MaterialTranslation translation(allocator);
        if (auto translated = material::TranslateMaterial(allocator, input, translation);
            !translated) {
            return translated;
        }

        for (const nodegraph::GraphDiagnostic& item : translation.diagnostics.items) {
            if (item.severity == nodegraph::GraphDiagnosticSeverity::Error) {
                first = item.code;
                return Result<void>::Success();
            }
        }
    }

    return Result<void>::Success();
}

// 함수 쪽 공유 파라미터 기본값이다(8.7절 14번 UX4b1b3b2 2): 덤프의 함수 호출 노드마다(참조가 이번
// 임포트에 있는 것) 그 함수 닫힘을 UE 순회 순서로 돈다. 열지 못하는 호출은 건너뛴다(그래프 번역이
// 번역 못 한 노드로 진단한다).
Result<void> CollectFunctionParameters(AssetImportContext& context,
                                       const UnrealExchangeImportOptions& options,
                                       const MaterialCookCatalog& catalog,
                                       const ExchangeAsset& asset,
                                       Array<ExchangeFunctionParameter>& out,
                                       Array<ExchangeSettingWarning>& warnings) noexcept {
    const JsonValue list = exchange_detail::Member(asset.data, NodesKey);
    for (usize index = 0; list.IsArray() && index < list.Size(); ++index) {
        const JsonValue node = list.At(index);
        const JsonValue ueClass = exchange_detail::Member(node, ClassKey);
        if (!ueClass.IsString() || ueClass.GetString() != FunctionCallClass) {
            continue;
        }

        const JsonValue path = exchange_detail::Member(
            exchange_detail::Member(exchange_detail::Member(node, PropertiesKey),
                                    MaterialFunctionKey),
            ObjectPathKey);
        const AssetId* id = path.IsString() ? options.references.Find(path.GetString()) : nullptr;
        if (id == nullptr) {
            continue;
        }

        auto opened = context.OpenAsset(*id);
        if (!opened) {
            if (opened.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(opened.Error());
            }

            continue;
        }

        // 호출 하나를 임시로 모아 성공했을 때만 붙인다(실패한 순회의 일부 값을 남기지 않는다).
        Array<ExchangeFunctionParameter> collectedValues(out.GetAllocator());
        auto collected = exchange_detail::CollectFunctionDefaults(
            context, catalog.Catalog(), opened.Value(), index, collectedValues, warnings);
        if (!collected) {
            if (collected.Error() == ErrorCode::OutOfMemory) {
                return collected;
            }

            continue;
        }

        for (ExchangeFunctionParameter& value : collectedValues) {
            if (auto pushed = out.TryPushBack(Move(value)); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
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
        (void)exchange_detail::ForwardSettingWarnings(context, warnings.View());
        return exchange_detail::FailTranslation(context, failure.code, translated.Error(),
                                                failure.detail);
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

    // 설정 번역이 낸 경고 수(Substrate 모드 ShadingModel 되돌림의 범위 — 8.8절 8번 4).
    const usize settingWarnings = warnings.Size();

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
    graph.loadTargets = &LoadReachTargets;
    graph.substrate = options->substrate;
    bool substrateMode = false;
    graph.substrateMode = &substrateMode;
    Array<ExchangeFunctionParameter> functionParameters(allocator);
    if (auto collected = CollectFunctionParameters(context, *options, catalog, asset,
                                                   functionParameters, warnings);
        !collected) {
        return collected;
    }

    graph.functionParameters = functionParameters.View();
    // 결과 3번(8.9절 10번 UX6b1): Unsupported 번역 실패면 Surface 엔진 기본 머티리얼 그래프다.
    bool defaulted = false;
    const auto useDefault = [&](AssetDiagnosticCode code, uint64 detail) noexcept -> Result<void> {
        // 사유가 경고 코드가 아니면 번역 경고로 남긴다(MaterialTranslationFailed는 detail이 진단
        // 코드, ParameterKindConflict는 V8 — 8.9절 10번 UX6b1 3).
        ExchangeSettingWarning reason;
        reason.code = code;
        reason.detail = detail;
        if (!AssetDiagnosticIsWarning(code)) {
            reason.code = AssetDiagnosticCode::MaterialTranslationWarning;
            reason.detail =
                code == AssetDiagnosticCode::ParameterKindConflict
                    ? static_cast<uint64>(material::MaterialDiagnosticCode::ParameterConflict)
                    : detail;
        }

        // 대체 사실을 숨기지 않는다(사유는 실패해도 먼저 남긴다 — 조용한 대체 금지).
        if (auto warned = context.Warn(reason.code, reason.detail); !warned) {
            return warned;
        }

        Log::Warning(LogUnrealMaterialImport,
                     "Unreal material {Path} is replaced with the engine default surface material "
                     "({Code} {Detail})",
                     options->objectPath.View(), StringView(AssetDiagnosticName(code)), detail);
        ExchangeMaterialFailure defaultFailure;
        if (auto built = TranslateExchangeDefaultMaterialGraph(
                graph, EngineDefaultSurfaceMaterialId, document, layout, defaultFailure);
            !built) {
            return exchange_detail::FailTranslation(context, defaultFailure.code, built.Error(),
                                                    defaultFailure.detail);
        }

        // 기본 그래프도 바깥 머티리얼 traits로 번역된다(MaterialSample은 펼쳐진다) — traits 쪽
        // 원인이면 대체해도 쿠킹이 막히므로 원래 사유로 실패한다.
        uint64 defaultError = 0;
        if (auto validated =
                ValidateTranslation(context, catalog, *names, document, traits, defaultError);
            !validated) {
            return validated;
        }

        if (defaultError != 0) {
            return context.Fail(AssetDiagnosticCode::MaterialTranslationFailed,
                                ErrorCode::Unsupported, defaultError);
        }

        defaulted = true;
        return Result<void>::Success();
    };

    if (auto translated =
            TranslateExchangeMaterialGraph(graph, document, layout, warnings, failure);
        !translated) {
        if (translated.Error() != ErrorCode::Unsupported || !FallsBackToDefault(failure.code) ||
            traits.domain != MaterialDomain::Surface) {
            // 실패 앞의 경고(번역 못 한 노드 목록 등)도 남긴다.
            (void)exchange_detail::ForwardSettingWarnings(context, warnings.View());
            return exchange_detail::FailTranslation(context, failure.code, translated.Error(),
                                                    failure.detail);
        }

        // 앞의 경고(번역 못 한 노드 목록 등)를 사유보다 먼저 남긴다.
        if (auto forwarded = exchange_detail::ForwardSettingWarnings(context, warnings.View());
            !forwarded) {
            return forwarded;
        }

        warnings.Clear();
        if (auto fallback = useDefault(failure.code, failure.detail); !fallback) {
            return fallback;
        }
    }

    // Substrate 모드면 ShadingModel 설정을 옮기지 않는다(8.8절 8번 4).
    if (substrateMode) {
        DropExchangeShadingModelSetting(traits, warnings, settingWarnings);
    }

    if (auto forwarded = exchange_detail::ForwardSettingWarnings(context, warnings.View());
        !forwarded) {
        return forwarded;
    }

    // 검증 번역(UX4b1b3b2 1 — 쿠킹 오류가 날 머티리얼은 받지 않는다, 결과 3번 그래프는 대체 안에서
    // 했다).
    uint64 translationError = 0;
    if (!defaulted) {
        if (auto validated =
                ValidateTranslation(context, catalog, *names, document, traits, translationError);
            !validated) {
            return validated;
        }
    }

    if (translationError != 0) {
        if (traits.domain != MaterialDomain::Surface) {
            return context.Fail(AssetDiagnosticCode::MaterialTranslationFailed,
                                ErrorCode::Unsupported, translationError);
        }

        if (auto fallback =
                useDefault(AssetDiagnosticCode::MaterialTranslationFailed, translationError);
            !fallback) {
            return fallback;
        }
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
        if (auto validated = exchange_detail::ValidateMaterialGraphSchema(
                context, catalog.Registry(), material.graph);
            !validated) {
            return validated;
        }
    }

    // 물리 재질 Hard 참조(19.3절 1번 — 쓰기 borrow를 놓은 뒤).
    const JsonValue physicalMaterial = exchange_detail::Member(
        exchange_detail::Member(asset.settings, PhysMaterialKey), ObjectPathKey);
    // null·대상 없음이면 비운다(재임포트도 새 값 — 19.3절 1번).
    const StringView physicalPath =
        physicalMaterial.IsString() ? physicalMaterial.GetString() : StringView();
    if (auto linked = exchange_detail::ImportReferenceField(
            context, *options, output.Value(), PhysicalMaterialField, physicalPath, allocator);
        !linked) {
        return linked;
    }

    // 참조 필드 동기화(쓰기 borrow를 놓은 뒤 — 동기화가 참조를 쓴다).
    MaterialImportDependencyOpener opener(context);
    const MaterialCookGatherContext gather{&registry, context.Access(), &opener};
    bool changed = false;
    if (auto synced = SyncMaterialReferences(gather, output.Value(), changed); !synced) {
        return synced;
    }

    if (!(opener.missing == AssetId{})) {
        return context.Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
    }

    // 결과 태그(8.9절 5번).
    if (auto tagged = context.AddTag(MaterialResultTag,
                                     defaulted ? MaterialResultDefault : MaterialResultTranslated);
        !tagged) {
        return tagged;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
