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
    exchange_detail::EnumValue(GeneralUsage, "General"),
    exchange_detail::EnumValue("MaterialLayer", "Layer"),
    exchange_detail::EnumValue("MaterialLayerBlend", "LayerBlend"),
};

// 값 이름 대응 테이블을 쓰는 enum 행이다.
template <usize Count>
constexpr ExchangeSettingRow EnumMapRow(StringView key, const ExchangeSettingRow (&values)[Count],
                                        StringView rocksKey) noexcept {
    return ExchangeSettingRow{key,     ExchangeSettingKind::EnumMap, 0, values, Count, StringView(),
                              rocksKey};
}

// 버리는 행이다.
constexpr ExchangeSettingRow IgnoreRow(StringView key) noexcept {
    return exchange_detail::Row(key, ExchangeSettingKind::Ignore);
}

// 설정 행 테이블이다(UX4b1b3a 4).
constexpr ExchangeSettingRow FunctionRows[] = {
    EnumMapRow(UsageKey, UsageValues, "usage"),
    exchange_detail::Row("Description"),
    exchange_detail::Row("UserExposedCaption"),
    exchange_detail::Row("bExposeToLibrary"),
    exchange_detail::Renamed("LibraryCategoriesText", "libraryCategories"),
    // 파생·편집기 값이다.
    IgnoreRow("StateId"),
    IgnoreRow("EditorOnlyData"),
    IgnoreRow("ThumbnailInfo"),
    IgnoreRow("PreviewBlendMode"),
    IgnoreRow("PreviewMaterialDomain"),
    IgnoreRow("CombinedInputTypes"),
    IgnoreRow("CombinedOutputTypes"),
    IgnoreRow("DependentFunctionExpressionCandidates"),
    IgnoreRow("bEnableNewHLSLGenerator"),
};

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
    if (auto read = exchange_detail::ReadImportDocument(context, ExchangeClass::MaterialFunction,
                                                        asset, options);
        !read) {
        return read;
    }

    // 4·5. blob 원본(함수 문서는 blob을 쓰지 않지만 같은 검사를 한다).
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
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
    graph.nodes = &catalog.Nodes();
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
        (void)exchange_detail::ForwardSettingWarnings(context, warnings.View());
        return exchange_detail::FailTranslation(context, failure.code, translated.Error(),
                                                failure.detail);
    }

    if (auto forwarded = exchange_detail::ForwardSettingWarnings(context, warnings.View());
        !forwarded) {
        return forwarded;
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (auto applied = exchange_detail::ApplyExchangeSettings(
            context, asset, *options, Span<const ExchangeSettingRow>(FunctionRows), output.Value(),
            allocator);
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
        if (auto validated = exchange_detail::ValidateMaterialGraphSchema(
                context, catalog.Registry(), function.graph);
            !validated) {
            return validated;
        }
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
