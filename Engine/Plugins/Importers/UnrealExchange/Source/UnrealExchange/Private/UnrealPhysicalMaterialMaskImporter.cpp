#include "ExchangeImporterCommon.h"
#include "ExchangeJsonRead.h"
#include "ExchangeMeshSettingTables.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ImageCodec/ImageDecode.h>
#include <MeshTools/Import/MaterialMaskImport.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <Texture/TextureSource.h>
#include <UnrealExchange/ExchangeTextureSource.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealPhysicalMaterialMaskImporter.h>

// 교환 물리 재질 마스크 A2f 임포터다(Docs/Design/UnrealExchange 19.5절, 10.6절 5–8번).

namespace rocks {

namespace unreal_physical_material_mask_import {

using exchange_detail::Renamed;
using exchange_detail::Row;

// 임포터 id·버전이다(19.5절 1번).
constexpr Guid ImporterId{0x3f8e52c17a944d06ull, 0xb1c795e0d24a6b38ull};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
constexpr StringView MaskKey = "mask";

// UPhysicalMaterialMask 덤프의 최상위 키다(19.5절 2번).
constexpr ExchangeSettingRow MaskRows[] = {
    Row("AssetImportData", ExchangeSettingKind::Ignore),
    Renamed("UVChannelIndex", "uvChannel"),
    Row("AddressX", ExchangeSettingKind::Enum),
    Row("AddressY", ExchangeSettingKind::Enum),
};

// data.mask를 색 번호로 바꾼다. null이면 out은 빈 그대로다. 실패는 진단을 남긴 결과다.
Result<void> ReadMask(AssetImportContext& context, const ExchangeAsset& asset,
                      Span<const Span<const uint8>> blobs, ImportedMaterialMask& out) noexcept {
    const JsonValue source = exchange_detail::Member(asset.data, MaskKey);
    if (!source.IsValid()) {
        return context.Fail(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData);
    }

    if (source.IsNull()) {
        return Result<void>::Success();
    }

    Allocator& allocator = out.cells.GetAllocator();
    ExchangeTextureSource converted(allocator);
    ExchangeTextureFailure failure;
    if (auto made = ConvertExchangeTextureSourceValue(asset, source, ExchangeClass::Texture2D,
                                                      blobs, converted, failure);
        !made) {
        return exchange_detail::FailTranslation(context, failure.code, made.Error(), 0);
    }

    // mip 0만 쓴다. 변환한 픽셀은 mip 0부터 차례다.
    const usize firstMip =
        usize{TextureSourceTexelBytes(converted.format)} * converted.sizeX * converted.sizeY;
    if (auto cut = converted.pixels.TryResize(firstMip); !cut) {
        return cut;
    }

    image::DecodedImage picture(allocator);
    picture.format = converted.format;
    picture.width = converted.sizeX;
    picture.height = converted.sizeY;
    picture.pixels = rocks::Move(converted.pixels);
    if (auto built = BuildMaterialMask(picture, out); !built) {
        const AssetDiagnosticCode code = built.Error() == ErrorCode::Unsupported
                                             ? AssetDiagnosticCode::UnsupportedSourceFormat
                                             : AssetDiagnosticCode::InvalidSource;
        return exchange_detail::FailImport(context, code, built.Error());
    }

    return out.unknownTexels == 0
               ? Result<void>::Success()
               : context.Warn(AssetDiagnosticCode::UnknownMaskColors, out.unknownTexels);
}

template <typename Function>
Result<void> WithMask(AssetImportContext& context, ObjectHandle output,
                      Function&& function) noexcept {
    auto borrowed =
        context.Registry().ResolveForWrite<PhysicalMaterialMask>(context.Access(), output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    function(*value.Value());
    return Result<void>::Success();
}

} // namespace unreal_physical_material_mask_import

Span<const ExchangeSettingRow> ExchangePhysicalMaterialMaskSettingRows() noexcept {
    return Span<const ExchangeSettingRow>(unreal_physical_material_mask_import::MaskRows);
}

UnrealPhysicalMaterialMaskImporter::UnrealPhysicalMaterialMaskImporter() noexcept {
    using namespace unreal_physical_material_mask_import;
    info_.id = ImporterId;
    info_.name = UnrealPhysicalMaterialMaskImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<PhysicalMaterialMask>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealPhysicalMaterialMaskImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_physical_material_mask_import;
    Allocator& allocator = context.Registry().ObjectAllocator();

    // 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(
            context, ExchangeClass::PhysicalMaterialMask, asset, options);
        !read) {
        return read;
    }

    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 그림이 틀리면 출력이 없다.
    ImportedMaterialMask mask(allocator);
    if (auto read = ReadMask(context, asset, blobs.View(), mask); !read) {
        return read;
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    // 재임포트도 새 임포트와 같은 결과다.
    if (auto reset = WithMask(context, output.Value(),
                              [](PhysicalMaterialMask& target) noexcept {
                                  target.uvChannel = 0;
                                  target.addressX = MaterialMaskAddress::Wrap;
                                  target.addressY = MaterialMaskAddress::Wrap;
                                  target.width = 0;
                                  target.height = 0;
                                  target.cells = BulkDataRef{};
                              });
        !reset) {
        return reset;
    }

    if (auto applied = exchange_detail::ApplyExchangeSettings(
            context, asset, *options, ExchangePhysicalMaterialMaskSettingRows(), output.Value(),
            allocator);
        !applied) {
        return applied;
    }

    BulkDataRef cells;
    if (!mask.cells.IsEmpty()) {
        auto added = context.AddBulk(output.Value(), rocks::Move(mask.cells));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        cells = added.Value();
    }

    bool valid = false;
    if (auto written = WithMask(context, output.Value(),
                                [&](PhysicalMaterialMask& target) noexcept {
                                    target.width = mask.width;
                                    target.height = mask.height;
                                    target.cells = cells;
                                    valid = target.Validate().IsOk();
                                });
        !written) {
        return written;
    }

    // UE는 UV 채널의 범위를 막지 않는다. 그런 마스크는 UE에서도 동작하지 않는다.
    if (!valid) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData);
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks
