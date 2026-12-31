#include "ExchangeImporterCommon.h"
#include "ExchangeJsonRead.h"
#include "ExchangeParameterOverrides.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealMaterialFunctionInstanceImporter.h>

// 교환 머티리얼 함수 인스턴스 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b3b1).

namespace rocks {

namespace unreal_material_function_instance_import {

// 임포터 id·버전이다(UX4b1b3b1 1).
constexpr Guid ImporterId{0x5e2a9c147b3d4f81ull, 0xa06ec94d2b7f3a18ull};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
constexpr StringView ParentKey = "Parent";
constexpr StringView ObjectPathKey = "objectPath";
constexpr StringView ParentField = "parent";
// 버리는 키다(UX4b1b3b1 2): UE 사슬 끝 함수(Rocks는 parent 사슬로 찾는다)·편집기 미리보기
// 인스턴스, UMaterialFunctionInterface의 파생·편집기 값(StateId·썸네일·에디터 데이터), 용도
// (MaterialFunctionUsage — 함수 인스턴스의 용도는 기반 함수의 것이다).
constexpr StringView IgnoredKeys[] = {"Base",          "PreviewMaterial",       "StateId",
                                      "ThumbnailInfo", "MaterialFunctionUsage", "EditorOnlyData"};

bool Ignored(StringView key) noexcept {
    for (const StringView& ignored : IgnoredKeys) {
        if (ignored == key) {
            return true;
        }
    }

    return false;
}

} // namespace unreal_material_function_instance_import

UnrealMaterialFunctionInstanceImporter::UnrealMaterialFunctionInstanceImporter() noexcept {
    using namespace unreal_material_function_instance_import;
    info_.id = ImporterId;
    info_.name = UnrealMaterialFunctionInstanceImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<MaterialFunctionInstance>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealMaterialFunctionInstanceImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_material_function_instance_import;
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
            context, ExchangeClass::MaterialFunctionInstance, asset, options);
        !read) {
        return read;
    }

    // 4·5. blob 원본(함수 인스턴스 문서는 blob이 없다 — 쓰지 않는 blob 원본을 거부하려고 모은다).
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 부모(UX4b1b3b1 6 — 없으면 펼칠 수 없다).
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

    // 자리 모으기(UX4b1b3b1 4 — 등록부는 쿠킹과 같은 구성).
    MaterialCookCatalog catalog(allocator, *names);
    if (auto ready = catalog.Initialize(); !ready) {
        return ready;
    }

    Array<exchange_detail::ParameterSite> sites(allocator);
    Array<ExchangeSettingWarning> warnings(allocator);
    bool parentMissing = false;
    if (auto collected = exchange_detail::CollectFunctionParameterSites(
            context, catalog.Catalog(), parent.Value(), sites, warnings, parentMissing);
        !collected) {
        // 실패 앞에 모인 경고도 남긴다(UX4b1b2 6과 같다).
        (void)exchange_detail::ForwardSettingWarnings(context, warnings.View());
        if (parentMissing) {
            return context.Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
        }

        return collected;
    }

    // 모르는 키(UX4b1b3b1 2).
    for (usize at = 0; at < asset.settings.Size(); ++at) {
        const StringView key = asset.settings.KeyAt(at);
        if (key == ParentKey || Ignored(key) || exchange_detail::IsParameterOverrideKey(key)) {
            continue;
        }

        ExchangeSettingWarning warning;
        warning.code = AssetDiagnosticCode::UnsupportedSetting;
        warning.detail = ExchangeUnknownSettingDetail;
        warning.key = key;
        if (auto pushed = warnings.TryPushBack(warning); !pushed) {
            return pushed;
        }
    }

    // parent와 override 배열을 한 번에 쓴다(UX4b1b3b1 5).
    StringBuilder<> text(allocator);
    JsonWriter writer(text);
    uint64 corruptDetail = 0;
    if (!writer.BeginObject() || !writer.Key(ParentField) ||
        !writer.String(parentPath.GetString())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto written = exchange_detail::WriteParameterOverrides(
            asset.settings, sites.View(), options->references, writer, warnings, corruptDetail);
        !written) {
        if (written.Error() == ErrorCode::CorruptData) {
            (void)exchange_detail::ForwardSettingWarnings(context, warnings.View());
            return context.Fail(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData,
                                corruptDetail);
        }

        return written;
    }

    if (!writer.EndObject()) {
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

    if (auto imported = exchange_detail::ImportExchangeJson(context, *options, text.View(),
                                                            output.Value(), allocator);
        !imported) {
        return imported;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
