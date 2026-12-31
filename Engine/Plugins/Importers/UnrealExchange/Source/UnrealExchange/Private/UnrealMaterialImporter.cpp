#include "ExchangeImporterCommon.h"
#include "ExchangeJsonRead.h"
#include "ExchangeMaterialGraphTables.h"
#include "ExchangeMaterialResult.h"
#include "ExchangeParameterOverrides.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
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
constexpr uint32 ImporterVersion = 4;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
constexpr StringView PreviewMeshKey = "PreviewMesh";
// 물리 재질 설정 키와 Rocks 필드다(19.3절 1번).
constexpr StringView PhysMaterialKey = "PhysMaterial";
constexpr StringView PhysicalMaterialField = "physicalMaterial";
// 물리 재질 마스크 설정 키와 Rocks 필드다(19.6절 1번).
constexpr StringView PhysMaterialMaskKey = "PhysMaterialMask";
constexpr StringView PhysicalMaterialMaskField = "physicalMaterialMask";
// Polyte 대체 머티리얼 설정 키, 그 안의 참조 키와 Rocks 필드다(8.7절 7번). 머티리얼은 UE처럼
// bEnableOverride를 보지 않는다(UMaterial::GetNaniteOverride).
constexpr StringView PolyteOverrideKey = "NaniteOverrideMaterial";
constexpr StringView PolyteOverrideMaterialKey = "OverrideMaterialEditor";
constexpr StringView PolyteOverrideField = "virtualizedGeometryOverride";
// 머티리얼 data의 출력 칸 키다(8.1절).
constexpr StringView OutputsKey = "outputs";
constexpr StringView OutputNameKey = "name";
constexpr StringView OutputFromKey = "from";
constexpr StringView OutputConstantKey = "constant";
// 출력 칸 테이블에 없는 칸 이름의 값이다.
constexpr uint64 UnknownOutputSlot = NumericLimits<uint32>::Max();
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

// 자기 보조 출력을 먼저 찾는 의존 열기다(8.9절 10번 UX6b2 6 — AssetImportContext::OpenAsset은 자기
// 출력을 받지 않는다). 나머지는 MaterialImportDependencyOpener가 연다(열지 못한 참조는 그 missing).
class OutputFirstOpener final : public CookDependencyOpener {
public:
    OutputFirstOpener(AssetImportContext& context, MaterialImportDependencyOpener& next) noexcept
        : context_(context), next_(next) {
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        for (usize index = 0; outputs != nullptr && index < ExchangeBakedPropertyCount; ++index) {
            if (outputs->textures[index].asset == id) {
                return context_.Registry().GetOutermost(context_.Access(), outputs->objects[index]);
            }
        }

        return next_.Open(id, failure);
    }

    // 결과 2번 보조 출력이다(없으면 null — 모두 next로 간다).
    const exchange_detail::ExchangeBakedOutputs* outputs = nullptr;

private:
    AssetImportContext& context_;
    MaterialImportDependencyOpener& next_;
};

// 출력 칸 이름의 출력 칸 테이블 행 번호다(MaterialBakedFallback 종류 2의 값 — 없으면
// UnknownOutputSlot).
uint64 OutputSlotRow(StringView name) noexcept {
    uint64 row = 0;
    for (const exchange_material_graph::OutputSlot& slot : exchange_material_graph::OutputSlots) {
        if (slot.ueName == name) {
            return row;
        }

        ++row;
    }

    return UnknownOutputSlot;
}

// 구운 9속성과 그 값을 내는 칸(MaterialAttributes·FrontMaterial — 굽기가 평가한다)이 아닌 이어진
// (연결이나 상수가 있는) 출력 칸마다 MaterialBakedFallback 종류 2다(UX6b2 5).
Result<void> WarnDroppedOutputs(AssetImportContext& context, const ExchangeAsset& asset) noexcept {
    const JsonValue outputs = exchange_detail::Member(asset.data, OutputsKey);
    for (usize index = 0; outputs.IsArray() && index < outputs.Size(); ++index) {
        const JsonValue entry = outputs.At(index);
        const JsonValue name = exchange_detail::Member(entry, OutputNameKey);
        const JsonValue from = exchange_detail::Member(entry, OutputFromKey);
        const JsonValue constant = exchange_detail::Member(entry, OutputConstantKey);
        const bool linked =
            (from.IsValid() && !from.IsNull()) || (constant.IsValid() && !constant.IsNull());
        if (!name.IsString() || !linked) {
            continue;
        }

        bool baked = name.GetString() == exchange_material_graph::AttributesSlot ||
                     name.GetString() == exchange_material_graph::FrontSlot;
        for (const StringView& property : ExchangeBakedPropertyNames) {
            baked = baked || property == name.GetString();
        }

        if (baked) {
            continue;
        }

        if (auto warned = context.Warn(AssetDiagnosticCode::MaterialBakedFallback,
                                       exchange_detail::BakedFallbackDetail(
                                           exchange_detail::BakedFallbackKind::DroppedOutput,
                                           OutputSlotRow(name.GetString())));
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

// 재임포트로 결과가 바뀌었으면 MaterialResultChanged다(8.9절 10번 UX6b3 1 — 옛 값은 옛 소유 기록
// 태그).
Result<void> WarnResultChanged(AssetImportContext& context, StringView objectPath,
                               StringView result) noexcept {
    const ImportTag* before =
        exchange_detail::FindChangedMaterialResult(context.PreviousTags(), result);
    if (before == nullptr) {
        return Result<void>::Success();
    }

    Log::Warning(LogUnrealMaterialImport,
                 "Unreal material {Path} changed its import result from {Old} to {New}; "
                 "material instances that use it must be reimported",
                 objectPath, before->value.View(), result);
    return context.Warn(AssetDiagnosticCode::MaterialResultChanged,
                        exchange_detail::MaterialResultChangedDetail(before->value.View(), result));
}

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
Result<void> ValidateTranslation(AssetImportContext& context, CookDependencyOpener& opener,
                                 const MaterialCookCatalog& catalog, NamePool& names,
                                 const nodegraph::GraphDocument& document,
                                 const material::MaterialTraitsDesc& traits,
                                 uint64& first) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    first = 0;
    const MaterialCookGatherContext gather{&context.Registry(), context.Access(), &opener,
                                           &catalog.Nodes()};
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
        input.sparseVolumeTextures = sources.SparseVolumeTextures();
        input.nodes = &catalog.Nodes();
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

    // 설정 번역이 낸 경고 수(Substrate 모드 ShadingModel 되돌림의 범위 — 8.8절 8번 4)와 되돌림 전
    // shading model(결과 2번은 되돌림이 없다 — UX6b2 4).
    const usize settingWarnings = warnings.Size();
    const material::ShadingModelPreset settingShading = traits.shadingModel;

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
    graph.nodes = &catalog.Nodes();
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
    // 의존 열기다(결과 2번이면 자기 보조 출력을 먼저 찾는다 — UX6b2 6).
    MaterialImportDependencyOpener dependencies(context);
    OutputFirstOpener opener(context, dependencies);
    exchange_detail::ExchangeBakedOutputs bakedOutputs;
    // 결과 2·3번(8.9절 10번 UX6b1·UX6b2): Unsupported 번역 실패면 baked가 객체일 때 구운 표면,
    // 아니면 Surface 엔진 기본 머티리얼 그래프다.
    const bool bakedAvailable =
        exchange_detail::Member(asset.data, exchange_detail::ExchangeBakedKey).IsObject();
    StringView result = exchange_detail::MaterialResultTranslated;
    // 결과 2번이다(UX6b2 2–6 — 사유 경고는 부르는 쪽이 먼저 남겼다).
    const auto useBaked = [&](AssetDiagnosticCode code, uint64 detail) noexcept -> Result<void> {
        Log::Warning(LogUnrealMaterialImport,
                     "Unreal material {Path} is replaced with its baked surface ({Code} {Detail})",
                     options->objectPath.View(), StringView(AssetDiagnosticName(code)), detail);
        if (auto warned = context.Warn(AssetDiagnosticCode::MaterialBakedFallback,
                                       exchange_detail::BakedFallbackDetail(
                                           exchange_detail::BakedFallbackKind::Applied, 0));
            !warned) {
            return warned;
        }

        // traits(UX6b2 4): Unlit 밖은 DefaultLit — 구운 9속성으로는 다른 모델의 칸을 채울 수 없다.
        // 검증 번역 실패 경로는 Substrate 되돌림 뒤라 되돌림 전 값으로 정한다.
        const material::ShadingModelPreset original = settingShading;
        traits.shadingModel = original == material::ShadingModelPreset::Unlit
                                  ? material::ShadingModelPreset::Unlit
                                  : material::ShadingModelPreset::DefaultLit;
        if (traits.shadingModel != original) {
            if (auto warned = context.Warn(AssetDiagnosticCode::MaterialBakedFallback,
                                           exchange_detail::BakedFallbackDetail(
                                               exchange_detail::BakedFallbackKind::ShadingModel,
                                               static_cast<uint64>(original)));
                !warned) {
                return warned;
            }
        }

        traits.tangentSpaceNormal = true;
        traits.useMaterialAttributes = false;
        traits.customizedUvCount = 0;
        substrateMode = false;
        if (auto dropped = WarnDroppedOutputs(context, asset); !dropped) {
            return dropped;
        }

        if (auto created =
                exchange_detail::CreateBakedTextures(context, asset, blobs.View(), bakedOutputs);
            !created) {
            return created;
        }

        opener.outputs = &bakedOutputs;
        ExchangeMaterialFailure bakedFailure;
        if (auto built = TranslateExchangeBakedMaterialGraph(
                graph, Span<const ExchangeBakedTexture>(bakedOutputs.textures), document, layout,
                bakedFailure);
            !built) {
            return exchange_detail::FailTranslation(context, bakedFailure.code, built.Error(),
                                                    bakedFailure.detail);
        }

        // 결과 2번 그래프도 검증 번역을 한다(UX6b2 6 — 남은 원인은 traits 쪽이다).
        uint64 bakedError = 0;
        if (auto validated =
                ValidateTranslation(context, opener, catalog, *names, document, traits, bakedError);
            !validated) {
            return validated;
        }

        if (bakedError != 0) {
            return context.Fail(AssetDiagnosticCode::MaterialTranslationFailed,
                                ErrorCode::Unsupported, bakedError);
        }

        result = exchange_detail::MaterialResultBaked;
        return Result<void>::Success();
    };

    const auto useFallback = [&](AssetDiagnosticCode code, uint64 detail) noexcept -> Result<void> {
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

        // 원래 그래프 소스 모으기가 열지 못한 참조는 대체 그래프와 상관없다(리뷰 반영 — 대체
        // 그래프의 모으기·동기화가 새로 기록한다).
        dependencies.missing = AssetId{};
        if (bakedAvailable) {
            return useBaked(code, detail);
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
        if (auto validated = ValidateTranslation(context, opener, catalog, *names, document, traits,
                                                 defaultError);
            !validated) {
            return validated;
        }

        if (defaultError != 0) {
            return context.Fail(AssetDiagnosticCode::MaterialTranslationFailed,
                                ErrorCode::Unsupported, defaultError);
        }

        result = exchange_detail::MaterialResultDefault;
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
        if (auto fallback = useFallback(failure.code, failure.detail); !fallback) {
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

    // 검증 번역(UX4b1b3b2 1 — 쿠킹 오류가 날 머티리얼은 받지 않는다, 결과 2·3번 그래프는 대체
    // 안에서 했다).
    uint64 translationError = 0;
    if (result == exchange_detail::MaterialResultTranslated) {
        if (auto validated = ValidateTranslation(context, opener, catalog, *names, document, traits,
                                                 translationError);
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
                useFallback(AssetDiagnosticCode::MaterialTranslationFailed, translationError);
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
    // null·대상 없음이면 비운다(재임포트도 새 값 — 19.3절 1번).
    if (auto linked = exchange_detail::ImportReferenceField(
            context, *options, output.Value(), PhysicalMaterialField,
            exchange_detail::Member(asset.settings, PhysMaterialKey), allocator);
        !linked) {
        return linked;
    }

    // Polyte 대체 머티리얼이다(Soft 참조 — 비우는 규칙은 물리 재질과 같다).
    if (auto linked = exchange_detail::ImportReferenceField(
            context, *options, output.Value(), PolyteOverrideField,
            exchange_detail::Member(exchange_detail::Member(asset.settings, PolyteOverrideKey),
                                    PolyteOverrideMaterialKey),
            allocator);
        !linked) {
        return linked;
    }

    // 마스크와 색마다의 물리 재질이다(19.6절 1번 — 비우는 규칙은 물리 재질과 같다).
    if (auto linked = exchange_detail::ImportReferenceField(
            context, *options, output.Value(), PhysicalMaterialMaskField,
            exchange_detail::Member(asset.settings, PhysMaterialMaskKey), allocator);
        !linked) {
        return linked;
    }

    if (auto linked = exchange_detail::ImportPhysicalMaterialMap(context, *options, asset.settings,
                                                                 output.Value(), allocator);
        !linked) {
        return linked;
    }

    // 참조 필드 동기화(쓰기 borrow를 놓은 뒤 — 동기화가 참조를 쓴다, 보조 출력은 자기 출력 열기).
    const MaterialCookGatherContext gather{&registry, context.Access(), &opener, &catalog.Nodes()};
    bool changed = false;
    if (auto synced = SyncMaterialReferences(gather, output.Value(), changed); !synced) {
        return synced;
    }

    if (!(dependencies.missing == AssetId{})) {
        return context.Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
    }

    // 결과 태그(8.9절 5번)와 재임포트 결과 변화(UX6b3).
    if (auto warned = WarnResultChanged(context, options->objectPath.View(), result); !warned) {
        return warned;
    }

    if (auto tagged = context.AddTag(exchange_detail::MaterialResultTag, result); !tagged) {
        return tagged;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
