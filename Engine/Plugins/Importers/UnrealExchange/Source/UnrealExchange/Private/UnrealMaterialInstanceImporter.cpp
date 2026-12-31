#include "ExchangeImporterCommon.h"
#include "ExchangeJsonRead.h"
#include "ExchangeMaterialValueTables.h"
#include "ExchangeMeshSettingTables.h"
#include "ExchangeParameterOverrides.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealMaterialInstanceImporter.h>

// 교환 머티리얼 인스턴스 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b2).

namespace rocks {

namespace unreal_material_instance_import {

// 임포터 id·버전이다(UX4b2 1).
constexpr Guid ImporterId{0x9d4e2b713c5a4f08ull, 0xb6e127a9c0d58f43ull};
constexpr uint32 ImporterVersion = 4;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
constexpr StringView ParentKey = "Parent";
constexpr StringView ObjectPathKey = "objectPath";
constexpr StringView BasePropertyKey = "BasePropertyOverrides";
constexpr StringView StaticRuntimeKey = "StaticParametersRuntime";
constexpr StringView StaticSwitchesKey = "StaticSwitchParameters";
constexpr StringView HasLayersKey = "bHasMaterialLayers";
constexpr StringView EditorOnlyDataKey = "EditorOnlyData";
constexpr StringView SubobjectPropertiesKey = "properties";
constexpr StringView StaticParametersKey = "StaticParameters";
constexpr StringView StaticMasksKey = "StaticComponentMaskParameters";
constexpr StringView UsageOverrideKey = "bOverride_UsageFlags";
constexpr StringView TraitOverridesField = "traitOverrides";
// 레이어 칸 경고의 key다(MS7 전 — UX4b2 6).
constexpr StringView LayersWarningKey = "MaterialLayers";
// 자리 번호가 없음이다.
constexpr usize NoSite = NumericLimits<usize>::Max();
// 교환 머티리얼 인스턴스 임포터의 로그 카테고리다(영어 문구).
inline constexpr LogCategory LogUnrealMaterialInstanceImport{"UnrealMaterialInstanceImport"};

// 결과 2번 부모의 Baked 자리를 찾는다(UX6b2 7 — callPath 빈 Texture 자리의 parameterId가 고정
// BakedParameterId). 하나라도 있으면 참이다.
bool FindBakedSites(Span<const exchange_detail::ParameterSite> sites,
                    usize (&found)[ExchangeBakedPropertyCount]) noexcept {
    bool any = false;
    for (usize property = 0; property < ExchangeBakedPropertyCount; ++property) {
        found[property] = NoSite;
        const Guid id = ExchangeBakedParameterId(property);
        for (usize index = 0; index < sites.Size() && found[property] == NoSite; ++index) {
            const exchange_detail::ParameterSite& site = sites[index];
            if (site.type == material::MaterialParameterType::Texture && site.callPath.IsEmpty() &&
                site.parameterId == id) {
                found[property] = index;
            }
        }

        any = any || found[property] != NoSite;
    }

    return any;
}

// UE FUserSceneTextureOverride → UserSceneTextureOverride(UX4b2 6).
constexpr ExchangeSettingRow UserSceneTextureMembers[] = {
    exchange_detail::Renamed("Key", "key"),
    exchange_detail::Renamed("Value", "value"),
};
constexpr usize UserSceneTextureMemberCount =
    sizeof(UserSceneTextureMembers) / sizeof(UserSceneTextureMembers[0]);
// UE FMaterialOverrideNanite → overrideVirtualizedGeometry와 virtualizedGeometryOverride(8.7절 14번
// UX4b2 6). OverrideMaterialEditor가 편집기의 값이고, 뒤 둘은 쿠킹한 값과 옛 형식의 값이다.
constexpr ExchangeSettingRow PolyteOverrideMembers[] = {
    exchange_detail::Renamed("bEnableOverride", "overrideVirtualizedGeometry"),
    ExchangeSettingRow{"OverrideMaterialEditor", ExchangeSettingKind::Reference, 0, nullptr, 0,
                       StringView(), "virtualizedGeometryOverride"},
    exchange_detail::Row("OverrideMaterial", ExchangeSettingKind::Ignore),
    exchange_detail::Row("OverrideMaterialRef", ExchangeSettingKind::Ignore),
};
constexpr usize PolyteOverrideMemberCount =
    sizeof(PolyteOverrideMembers) / sizeof(PolyteOverrideMembers[0]);
constexpr StringView LightmassKey = "LightmassSettings";
constexpr StringView LightBakeField = "lightBakeOverrides";
constexpr StringView UsageValueKey = "UsageFlags";
constexpr StringView TerrainLayersKey = "TerrainLayerWeightParameters";
constexpr StringView EditorLayersKey = "MaterialLayers";
constexpr StringView RuntimeLayersKey = "MaterialLayers";
// 레이어 경고의 detail이다(MS7 전 — 칸 번호가 아니다).
constexpr uint64 LayersWarningDetail = 0;

// 설정 행 표다(UX4b2 2·5·6 — override 배열·trait·static·blendable 칸은 코드가 쓴다).
constexpr ExchangeSettingRow InstanceRows[] = {
    ExchangeSettingRow{ParentKey, ExchangeSettingKind::Reference, 0, nullptr, 0, StringView(),
                       "parent"},
    exchange_detail::Renamed("bOverridePhysMaterial", "overridePhysicalMaterial"),
    ExchangeSettingRow{"PhysMaterial", ExchangeSettingKind::Reference, 0, nullptr, 0, StringView(),
                       "physicalMaterial"},
    ExchangeSettingRow{"PhysMaterialMask", ExchangeSettingKind::Reference, 0, nullptr, 0,
                       StringView(), "physicalMaterialMask"},
    // 코드가 옮긴다(19.6절 1번).
    exchange_detail::Row("PhysicalMaterialMap", ExchangeSettingKind::Ignore),
    ExchangeSettingRow{"NaniteOverrideMaterial", ExchangeSettingKind::Flatten, 0,
                       PolyteOverrideMembers, PolyteOverrideMemberCount, StringView(),
                       StringView()},
    exchange_detail::UnsupportedRow("bOverrideSubsurfaceProfile", "false"),
    exchange_detail::UnsupportedRow("bOverrideSpecularProfile", "false"),
    exchange_detail::UnsupportedRow("bOverrideToonProfile", "false"),
    ExchangeSettingRow{"UserSceneTextureOverrides", ExchangeSettingKind::StructArray, 0,
                       UserSceneTextureMembers, UserSceneTextureMemberCount, StringView(),
                       "userSceneTextureOverrides"},
    exchange_detail::Row(LightmassKey, ExchangeSettingKind::Ignore),
    // 코드가 쓰는 칸이다(3·4).
    exchange_detail::Row("ScalarParameterValues", ExchangeSettingKind::Ignore),
    exchange_detail::Row("VectorParameterValues", ExchangeSettingKind::Ignore),
    exchange_detail::Row("DoubleVectorParameterValues", ExchangeSettingKind::Ignore),
    exchange_detail::Row("TextureParameterValues", ExchangeSettingKind::Ignore),
    exchange_detail::Row("TextureCollectionParameterValues", ExchangeSettingKind::Ignore),
    exchange_detail::Row("ParameterCollectionParameterValues", ExchangeSettingKind::Ignore),
    exchange_detail::Row("RuntimeVirtualTextureParameterValues", ExchangeSettingKind::Ignore),
    exchange_detail::Row("SparseVolumeTextureParameterValues", ExchangeSettingKind::Ignore),
    exchange_detail::Row("FontParameterValues", ExchangeSettingKind::Ignore),
    exchange_detail::Row(BasePropertyKey, ExchangeSettingKind::Ignore),
    exchange_detail::Row(StaticRuntimeKey, ExchangeSettingKind::Ignore),
    exchange_detail::Row(EditorOnlyDataKey, ExchangeSettingKind::Ignore),
    exchange_detail::Row("bOverrideBlendableLocation", ExchangeSettingKind::Ignore),
    exchange_detail::Row("BlendableLocationOverride", ExchangeSettingKind::Ignore),
    exchange_detail::Row("bOverrideBlendablePriority", ExchangeSettingKind::Ignore),
    exchange_detail::Row("BlendablePriorityOverride", ExchangeSettingKind::Ignore),
    // 파생·편집기·쿠킹 캐시 칸이다(6).
    exchange_detail::Row("ParameterStateId", ExchangeSettingKind::Ignore),
    exchange_detail::Row("bHasStaticPermutationResource", ExchangeSettingKind::Ignore),
    exchange_detail::Row("EnumerationObjects", ExchangeSettingKind::Ignore),
    exchange_detail::Row("ReferencedTextureGuids", ExchangeSettingKind::Ignore),
    exchange_detail::Row("SubsurfaceProfile", ExchangeSettingKind::Ignore),
    exchange_detail::Row("SubsurfaceProfiles", ExchangeSettingKind::Ignore),
    exchange_detail::Row("SpecularProfileOverride", ExchangeSettingKind::Ignore),
    exchange_detail::Row("SpecularProfiles", ExchangeSettingKind::Ignore),
    exchange_detail::Row("ToonProfileOverride", ExchangeSettingKind::Ignore),
    exchange_detail::Row("ToonProfiles", ExchangeSettingKind::Ignore),
    exchange_detail::Row("NeuralProfile", ExchangeSettingKind::Ignore),
    exchange_detail::Row("TextureStreamingDataVersion", ExchangeSettingKind::Ignore),
    exchange_detail::Row("TextureStreamingData", ExchangeSettingKind::Ignore),
    exchange_detail::Row("ReferencedDefaultTextures", ExchangeSettingKind::Ignore),
    exchange_detail::Row("AssetUserData", ExchangeSettingKind::Ignore),
    exchange_detail::Row("bIncludedInBaseGame", ExchangeSettingKind::Ignore),
    exchange_detail::Row("PreviewMesh", ExchangeSettingKind::Ignore),
    exchange_detail::Row("ThumbnailInfo", ExchangeSettingKind::Ignore),
    exchange_detail::Row("LayerParameterExpansion", ExchangeSettingKind::Ignore),
    exchange_detail::Row("ParameterOverviewExpansion", ExchangeSettingKind::Ignore),
    exchange_detail::Row("AssetImportData", ExchangeSettingKind::Ignore),
    exchange_detail::Row("LightingGuid", ExchangeSettingKind::Ignore),
};

// trait override 값 종류다(UX4b2 4).
enum class TraitKind : uint8 {
    Bool,
    Float,
    Int,
    ShadingModel,
    BlendMode,
    BlendableLocation
};

// trait override 하나다: flag 칸이 참이면 value 칸(member가 있으면 그 안 칸)을 rocks 칸에 쓴다.
struct TraitRow {
    StringView flag;
    StringView value;
    StringView member;
    StringView rocks;
    TraitKind kind;
};

// BasePropertyOverrides 안의 칸이다(UE FMaterialInstanceBasePropertyOverrides).
constexpr TraitRow BaseTraitRows[] = {
    {"bOverride_OpacityMaskClipValue",
     "OpacityMaskClipValue",
     {},
     "opacityMaskClipValue",
     TraitKind::Float},
    {"bOverride_BlendMode", "BlendMode", {}, "blendMode", TraitKind::BlendMode},
    {"bOverride_ShadingModel", "ShadingModel", {}, "shadingModel", TraitKind::ShadingModel},
    {"bOverride_DitheredLODTransition",
     "DitheredLODTransition",
     {},
     "ditheredLodTransition",
     TraitKind::Bool},
    {"bOverride_CastDynamicShadowAsMasked",
     "bCastDynamicShadowAsMasked",
     {},
     "castDynamicShadowAsMasked",
     TraitKind::Bool},
    {"bOverride_TwoSided", "TwoSided", {}, "twoSided", TraitKind::Bool},
    {"bOverride_bIsThinSurface", "bIsThinSurface", {}, "thinSurface", TraitKind::Bool},
    {"bOverride_OutputTranslucentVelocity",
     "bOutputTranslucentVelocity",
     {},
     "outputTranslucentVelocity",
     TraitKind::Bool},
    {"bOverride_bHasPixelAnimation",
     "bHasPixelAnimation",
     {},
     "hasPixelAnimation",
     TraitKind::Bool},
    {"bOverride_bEnableTessellation",
     "bEnableTessellation",
     {},
     "enableTessellation",
     TraitKind::Bool},
    {"bOverride_DisplacementScaling", "DisplacementScaling", "Magnitude", "displacementMagnitude",
     TraitKind::Float},
    {"bOverride_DisplacementScaling", "DisplacementScaling", "Center", "displacementCenter",
     TraitKind::Float},
    {"bOverride_bEnableDisplacementFade",
     "bEnableDisplacementFade",
     {},
     "enableDisplacementFade",
     TraitKind::Bool},
    {"bOverride_DisplacementFadeRange", "DisplacementFadeRange", "StartSizePixels",
     "displacementFadeStartSizePixels", TraitKind::Float},
    {"bOverride_DisplacementFadeRange", "DisplacementFadeRange", "EndSizePixels",
     "displacementFadeEndSizePixels", TraitKind::Float},
    {"bOverride_MaxWorldPositionOffsetDisplacement",
     "MaxWorldPositionOffsetDisplacement",
     {},
     "maxWorldPositionOffset",
     TraitKind::Float},
    {"bOverride_CompatibleWithLumenCardSharing",
     "bCompatibleWithLumenCardSharing",
     {},
     "surfaceCacheSharing",
     TraitKind::Bool},
};

// LightmassSettings의 켜진 override다(UE FLightmassMaterialInterfaceSettings → lightBakeOverrides).
constexpr TraitRow LightmassRows[] = {
    {"bOverrideCastShadowAsMasked",
     "bCastShadowAsMasked",
     {},
     "castShadowAsMasked",
     TraitKind::Bool},
    {"bOverrideEmissiveBoost", "EmissiveBoost", {}, "emissiveBoost", TraitKind::Float},
    {"bOverrideDiffuseBoost", "DiffuseBoost", {}, "diffuseBoost", TraitKind::Float},
    {"bOverrideExportResolutionScale",
     "ExportResolutionScale",
     {},
     "exportResolutionScale",
     TraitKind::Float},
};

// 인스턴스 최상위 칸이다.
constexpr TraitRow InstanceTraitRows[] = {
    {"bOverrideBlendableLocation",
     "BlendableLocationOverride",
     {},
     "blendableLocation",
     TraitKind::BlendableLocation},
    {"bOverrideBlendablePriority",
     "BlendablePriorityOverride",
     {},
     "blendablePriority",
     TraitKind::Int},
};

// object의 멤버 가운데 rows(flag·value)와 extra에 없는 것은 UnsupportedSetting(key = 멤버)이다.
Result<void> WarnUnknownMembers(JsonValue object, Span<const TraitRow> rows,
                                Span<const StringView> extra,
                                Array<ExchangeSettingWarning>& warnings) noexcept;

ExchangeSettingWarning Warning(AssetDiagnosticCode code, uint64 detail, StringView key) noexcept {
    ExchangeSettingWarning warning;
    warning.code = code;
    warning.detail = detail;
    warning.key = key;
    return warning;
}

// enum 값 표에서 UE 값의 Rocks 이름이다(없거나 Rocks에 없는 값이면 빈 값).
StringView MapEnum(Span<const ExchangeSettingRow> values, StringView value) noexcept {
    for (const ExchangeSettingRow& row : values) {
        if (row.ueKey == value) {
            return row.rocksKey;
        }
    }

    return {};
}

// rows의 켜진 override를 writer의 열린 객체에 쓴다. 받지 못하는 값은 UnsupportedSetting이다.
// substrate는 프로젝트의 Substrate 설정이고, 색 투과 블렌드를 그대로 옮길지 정한다(머티리얼 설정과
// 같다 — 8.8절 3번).
Result<void> WriteTraits(JsonValue source, Span<const TraitRow> rows, bool substrate,
                         JsonWriter& writer, Array<ExchangeSettingWarning>& warnings) noexcept {
    for (const TraitRow& row : rows) {
        const JsonValue flag = exchange_detail::Member(source, row.flag);
        if (!flag.IsBool() || !flag.GetBool()) {
            continue;
        }

        JsonValue value = exchange_detail::Member(source, row.value);
        if (!row.member.IsEmpty()) {
            value = exchange_detail::Member(value, row.member);
        }

        StringView enumName;
        bool valid = false;
        switch (row.kind) {
        case TraitKind::Bool:
            valid = value.IsBool();
            break;
        case TraitKind::Float:
        case TraitKind::Int:
            valid = value.IsNumber();
            break;
        case TraitKind::ShadingModel:
        case TraitKind::BlendMode:
        case TraitKind::BlendableLocation: {
            const Span<const ExchangeSettingRow> table =
                row.kind == TraitKind::ShadingModel ? ExchangeShadingModelValues()
                : row.kind == TraitKind::BlendMode  ? ExchangeBlendModeValues()
                                                    : ExchangeBlendableLocationValues();
            enumName = value.IsString() ? MapEnum(table, value.GetString()) : StringView();
            if (substrate && row.kind == TraitKind::BlendMode && value.IsString() &&
                value.GetString() == ExchangeColoredTransmittanceBlend) {
                enumName = ExchangeColoredTransmittanceMode;
            }

            valid = !enumName.IsEmpty();
            break;
        }
        }

        if (!valid) {
            if (auto pushed = warnings.TryPushBack(
                    Warning(AssetDiagnosticCode::UnsupportedSetting, 0, row.flag));
                !pushed) {
                return pushed;
            }

            continue;
        }

        const bool written = writer.Key(row.rocks) &&
                             (enumName.IsEmpty() ? writer.Value(value) : writer.String(enumName));
        if (!written) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> WarnUnknownMembers(JsonValue object, Span<const TraitRow> rows,
                                Span<const StringView> extra,
                                Array<ExchangeSettingWarning>& warnings) noexcept {
    for (usize at = 0; object.IsObject() && at < object.Size(); ++at) {
        const StringView key = object.KeyAt(at);
        bool known = false;
        for (const TraitRow& row : rows) {
            known = known || row.flag == key || row.value == key;
        }

        for (const StringView& other : extra) {
            known = known || other == key;
        }

        if (!known) {
            if (auto pushed = warnings.TryPushBack(Warning(AssetDiagnosticCode::UnsupportedSetting,
                                                           ExchangeUnknownSettingDetail, key));
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace unreal_material_instance_import

UnrealMaterialInstanceImporter::UnrealMaterialInstanceImporter() noexcept {
    using namespace unreal_material_instance_import;
    info_.id = ImporterId;
    info_.name = UnrealMaterialInstanceImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<MaterialInstance>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealMaterialInstanceImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_material_instance_import;
    ObjectRegistry& registry = context.Registry();
    Allocator& allocator = registry.ObjectAllocator();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(
            context, ExchangeClass::MaterialInstanceConstant, asset, options);
        !read) {
        return read;
    }

    // 4·5. blob 원본(인스턴스 문서는 blob이 없다 — 쓰지 않는 blob 원본을 거부하려고 모은다).
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 부모(UX4b2 2).
    const JsonValue parentPath =
        exchange_detail::Member(exchange_detail::Member(asset.settings, ParentKey), ObjectPathKey);
    const AssetId* parentId =
        parentPath.IsString() ? options->references.Find(parentPath.GetString()) : nullptr;
    if (parentId == nullptr) {
        return context.Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
    }

    auto parent = context.OpenAsset(*parentId);
    if (!parent) {
        return parent.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(parent.Error())
                   : context.Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
    }

    // 자리 모으기(UX4b2 3 — 등록부는 쿠킹과 같은 구성).
    MaterialCookCatalog catalog(allocator, *names);
    if (auto ready = catalog.Initialize(); !ready) {
        return ready;
    }

    Array<exchange_detail::ParameterSite> sites(allocator);
    Array<ExchangeSettingWarning> warnings(allocator);
    bool parentMissing = false;
    if (auto collected = exchange_detail::CollectMaterialParameterSites(
            context, catalog.Catalog(), parent.Value(), sites, warnings, parentMissing);
        !collected) {
        (void)exchange_detail::ForwardSettingWarnings(context, warnings.View());
        if (parentMissing) {
            return context.Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
        }

        return collected;
    }

    // 레이어는 MS7 전이다(UX4b2 6).
    const JsonValue runtime = exchange_detail::Member(asset.settings, StaticRuntimeKey);
    const JsonValue hasLayers = exchange_detail::Member(runtime, HasLayersKey);
    if (hasLayers.IsBool() && hasLayers.GetBool()) {
        if (auto pushed = warnings.TryPushBack(Warning(AssetDiagnosticCode::UnsupportedSetting,
                                                       LayersWarningDetail, LayersWarningKey));
            !pushed) {
            return pushed;
        }
    }

    // override 배열·trait override(UX4b2 3·4).
    const JsonValue basePropertyOverrides =
        exchange_detail::Member(asset.settings, BasePropertyKey);
    const JsonValue usage = exchange_detail::Member(basePropertyOverrides, UsageOverrideKey);
    if (usage.IsValid() && !(usage.IsNumber() && usage.TryGetDouble().Value() == 0.0)) {
        if (auto pushed = warnings.TryPushBack(
                Warning(AssetDiagnosticCode::UnsupportedSetting, 0, UsageOverrideKey));
            !pushed) {
            return pushed;
        }
    }

    const JsonValue editorStatics = exchange_detail::Member(
        exchange_detail::Member(exchange_detail::Member(asset.settings, EditorOnlyDataKey),
                                SubobjectPropertiesKey),
        StaticParametersKey);
    const JsonValue staticMasks = exchange_detail::Member(editorStatics, StaticMasksKey);
    const JsonValue lightmass = exchange_detail::Member(asset.settings, LightmassKey);

    // 코드가 읽는 구조의 모르는 멤버와 옮기지 않는 칸(UX4b2 6).
    const StringView baseExtra[] = {UsageOverrideKey, UsageValueKey};
    const StringView runtimeExtra[] = {StaticSwitchesKey, RuntimeLayersKey, HasLayersKey};
    const StringView editorExtra[] = {StaticMasksKey, TerrainLayersKey, EditorLayersKey};
    if (auto checked = WarnUnknownMembers(basePropertyOverrides,
                                          Span<const TraitRow>(BaseTraitRows), baseExtra, warnings);
        !checked) {
        return checked;
    }

    if (auto checked =
            WarnUnknownMembers(lightmass, Span<const TraitRow>(LightmassRows), {}, warnings);
        !checked) {
        return checked;
    }

    if (auto checked = WarnUnknownMembers(runtime, {}, runtimeExtra, warnings); !checked) {
        return checked;
    }

    if (auto checked = WarnUnknownMembers(editorStatics, {}, editorExtra, warnings); !checked) {
        return checked;
    }

    const JsonValue terrain = exchange_detail::Member(editorStatics, TerrainLayersKey);
    if (terrain.IsValid() && !(terrain.IsArray() && terrain.Size() == 0)) {
        if (auto pushed = warnings.TryPushBack(
                Warning(AssetDiagnosticCode::UnsupportedSetting, 0, TerrainLayersKey));
            !pushed) {
            return pushed;
        }
    }

    StringBuilder<> text(allocator);
    JsonWriter writer(text);
    uint64 corruptDetail = 0;
    if (!writer.BeginObject()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 결과 2번 부모(UX6b2 7): 자기 보조 출력을 Baked 자리에 걸고 UE override는 옮기지 않는다.
    usize bakedSites[ExchangeBakedPropertyCount];
    const bool bakedParent = FindBakedSites(sites.View(), bakedSites);
    exchange_detail::ExchangeBakedOutputs bakedOutputs;
    exchange_detail::ExchangeLocalOutput locals[ExchangeBakedPropertyCount];
    usize localCount = 0;
    Result<void> written = Result<void>::Success();
    if (bakedParent) {
        const usize dropped = exchange_detail::CountParameterOverrides(
            asset.settings, exchange_detail::Member(runtime, StaticSwitchesKey), staticMasks);
        exchange_detail::BakedOverride overrides[ExchangeBakedPropertyCount];
        usize overrideCount = 0;
        if (exchange_detail::Member(asset.data, exchange_detail::ExchangeBakedKey).IsObject()) {
            Log::Info(LogUnrealMaterialInstanceImport,
                      "Unreal material instance {Path} uses its own baked surface; {Count} "
                      "parameter overrides are already baked and not imported",
                      options->objectPath.View(), dropped);
            if (auto created = exchange_detail::CreateBakedTextures(context, asset, blobs.View(),
                                                                    bakedOutputs);
                !created) {
                (void)exchange_detail::ForwardSettingWarnings(context, warnings.View());
                return created;
            }

            for (usize property = 0; property < ExchangeBakedPropertyCount; ++property) {
                locals[localCount++] = {exchange_detail::ExchangeBakedOutputKeys[property],
                                        bakedOutputs.objects[property]};
                if (bakedSites[property] != NoSite) {
                    overrides[overrideCount++] = {
                        &sites[bakedSites[property]],
                        exchange_detail::ExchangeBakedOutputKeys[property]};
                }
            }
        } else {
            Log::Warning(LogUnrealMaterialInstanceImport,
                         "Unreal material instance {Path} has no baked result; it keeps the baked "
                         "surface of its parent and {Count} parameter overrides are lost",
                         options->objectPath.View(), dropped);
            if (auto pushed = warnings.TryPushBack(
                    Warning(AssetDiagnosticCode::MaterialBakedFallback,
                            exchange_detail::BakedFallbackDetail(
                                exchange_detail::BakedFallbackKind::InstanceNotBaked, 0),
                            {}));
                !pushed) {
                return pushed;
            }
        }

        written = exchange_detail::WriteBakedOverrides(
            Span<const exchange_detail::BakedOverride>(overrides, overrideCount),
            options->references, writer, warnings);
    } else {
        written = exchange_detail::WriteParameterOverrides(
            asset.settings, sites.View(), options->references, writer, warnings, corruptDetail,
            exchange_detail::Member(runtime, StaticSwitchesKey), staticMasks);
    }

    if (!written) {
        if (written.Error() == ErrorCode::CorruptData) {
            (void)exchange_detail::ForwardSettingWarnings(context, warnings.View());
            return context.Fail(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData,
                                corruptDetail);
        }

        return written;
    }

    if (!writer.Key(TraitOverridesField) || !writer.BeginObject()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto written = WriteTraits(basePropertyOverrides, Span<const TraitRow>(BaseTraitRows),
                                   options->substrate, writer, warnings);
        !written) {
        return written;
    }

    if (auto written = WriteTraits(asset.settings, Span<const TraitRow>(InstanceTraitRows),
                                   options->substrate, writer, warnings);
        !written) {
        return written;
    }

    if (!writer.EndObject() || !writer.Key(LightBakeField) || !writer.BeginObject()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto written = WriteTraits(lightmass, Span<const TraitRow>(LightmassRows),
                                   options->substrate, writer, warnings);
        !written) {
        return written;
    }

    if (!writer.EndObject() || !writer.EndObject()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto finished = writer.Finish(); !finished) {
        return Result<void>::Failure(finished.Error());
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
            context, asset, *options, Span<const ExchangeSettingRow>(InstanceRows), output.Value(),
            allocator);
        !applied) {
        return applied;
    }

    if (auto linked = exchange_detail::ImportPhysicalMaterialMap(context, *options, asset.settings,
                                                                 output.Value(), allocator);
        !linked) {
        return linked;
    }

    if (auto imported = exchange_detail::ImportExchangeJson(
            context, *options, text.View(), output.Value(), allocator,
            Span<const exchange_detail::ExchangeLocalOutput>(locals, localCount));
        !imported) {
        return imported;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
