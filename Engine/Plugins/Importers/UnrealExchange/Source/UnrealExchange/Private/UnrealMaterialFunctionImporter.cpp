#include "ExchangeImporterCommon.h"
#include "ExchangeJsonRead.h"
#include "ExchangeMeshSettingTables.h"

#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <UnrealExchange/ExchangeMaterialGraph.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealMaterialFunctionImporter.h>

// 교환 머티리얼 함수 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b3a 4).

namespace rocks {

namespace unreal_material_function_import {

using namespace exchange_detail;
using Kind = ExchangeSettingKind;

// 임포터 id·버전이다(UX4b1b3a 4).
constexpr Guid ImporterId{0x3b8e5f21c7a04d96ull, 0x8e2d41f06c9a7b35ull};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
constexpr StringView UsageKey = "MaterialFunctionUsage";
// 일반 용도의 UE 값 이름이다(파라미터 공유 — UX4b1b3a 3).
constexpr StringView GeneralUsage = "Default";

// UE EMaterialFunctionUsage → MaterialFunctionUsage.
constexpr ExchangeSettingRow UsageValues[] = {
    EnumValue(GeneralUsage, "General"),
    EnumValue("MaterialLayer", "Layer"),
    EnumValue("MaterialLayerBlend", "LayerBlend"),
};

// 설정 행 표다(UX4b1b3a 4).
constexpr ExchangeSettingRow FunctionRows[] = {
    ExchangeSettingRow{UsageKey, Kind::EnumMap, 0, UsageValues, 3, StringView(), "usage"},
    Row("Description"),
    Row("UserExposedCaption"),
    Row("bExposeToLibrary"),
    Renamed("LibraryCategoriesText", "libraryCategories"),
    // 파생·편집기 값이다.
    Row("StateId", Kind::Ignore),
    Row("EditorOnlyData", Kind::Ignore),
    Row("ThumbnailInfo", Kind::Ignore),
    Row("PreviewBlendMode", Kind::Ignore),
    Row("PreviewMaterialDomain", Kind::Ignore),
    Row("CombinedInputTypes", Kind::Ignore),
    Row("CombinedOutputTypes", Kind::Ignore),
    Row("DependentFunctionExpressionCandidates", Kind::Ignore),
    Row("bEnableNewHLSLGenerator", Kind::Ignore),
};

static_assert(sizeof(UsageValues) / sizeof(UsageValues[0]) == 3,
              "usage value table must match its row count");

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

} // namespace unreal_material_function_import

UnrealMaterialFunctionImporter::UnrealMaterialFunctionImporter() noexcept {
    using namespace unreal_material_function_import;
    info_.id = ImporterId;
    info_.name = UnrealMaterialFunctionImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<MaterialFunction>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealMaterialFunctionImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_material_function_import;
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = ReadImportDocument(context, ExchangeClass::MaterialFunction, asset, options);
        !read) {
        return read;
    }

    // 4·5. blob 원본(함수 문서는 blob을 쓰지 않지만 같은 검사를 한다).
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 그래프 번역(UX4b1b3a 3 — 등록부는 쿠킹과 같은 구성).
    MaterialCookCatalog catalog(allocator, *names);
    if (auto ready = catalog.Initialize(); !ready) {
        return ready;
    }

    const JsonValue usage = asset.settings.Find(UsageKey);
    const material::MaterialTraitsDesc traits;
    nodegraph::GraphDocument document(allocator);
    nodegraph::GraphDocumentLayout layout(allocator);
    Array<ExchangeSettingWarning> warnings(allocator);
    ExchangeMaterialFailure failure;
    ExchangeMaterialGraphInput graph;
    graph.asset = &asset;
    graph.traits = &traits;
    graph.nodeTypes = &catalog.Registry();
    graph.catalog = &catalog.Catalog();
    graph.registry = &registry;
    graph.access = context.Access();
    graph.references = &options->references;
    graph.allocator = &allocator;
    graph.substrate = options->substrate;
    graph.function = true;
    // 키가 없으면 UE 기본값(Default)이다.
    graph.sharedParameters =
        !usage.IsValid() || (usage.IsString() && usage.GetString() == GeneralUsage);
    if (auto translated =
            TranslateExchangeMaterialGraph(graph, document, layout, warnings, failure);
        !translated) {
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

    if (auto applied = ApplyExchangeSettings(context, asset, *options,
                                             Span<const ExchangeSettingRow>(FunctionRows),
                                             output.Value(), allocator);
        !applied) {
        return applied;
    }

    {
        auto borrowed =
            registry.ResolveForWrite<MaterialFunction>(context.Access(), output.Value());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        MaterialFunction& function = *pointer.Value();
        function.graph = rocks::Move(document);
        function.layout = rocks::Move(layout);
        if (auto validated =
                ValidateMaterialGraphSchema(context, catalog.Registry(), function.graph);
            !validated) {
            return validated;
        }
    }

    return AddExchangeTags(context, *options);
}

} // namespace rocks
