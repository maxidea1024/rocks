#include <MeshTools/Import/PhysicalMaterialMaskImporter.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ImageCodec/ImageDecode.h>
#include <MeshTools/Import/MaterialMaskImport.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>

// 물리 재질 마스크 임포터다(Docs/Design/PhysicsModule 14.12절).
namespace physical_material_mask_importer_file {

using namespace rocks;

namespace {

constexpr LogCategory LogMaterialMaskImport{"MaterialMaskImport"};
constexpr Guid MaskImporterId{0x6d1f0a7be45c4932ull, 0xa7e39c5280bd164full};
constexpr StringView MaskExtensions[] = {"png", "jpg", "jpeg", "bmp", "tga"};

// 그림 파일을 마스크로 읽는다(실패는 진단을 남긴 결과).
Result<void> ReadMask(AssetImportContext& context, ImportedMaterialMask& mask) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    const AssetImportSource& source = context.Sources()[0];
    // 마스크보다 큰 그림은 풀기 전에 거부한다.
    image::ImageDecodeLimits limits;
    limits.maxDimension = MaxMaterialMaskSize;
    image::ImageDecodeResult decoded(allocator);
    if (auto done = image::DecodeImage(allocator, source.bytes, image::ImageFileFormat::Unknown,
                                       limits, decoded, source.path);
        !done) {
        return context.Fail(decoded.failure.code, decoded.failure.error, 0);
    }

    for (const image::ImageDecodeWarning& warning : decoded.warnings) {
        // 색 공간은 여덟 색(채널마다 0이나 최댓값)을 바꾸지 않는다.
        if (warning.code == AssetDiagnosticCode::NonSrgbSource) {
            continue;
        }

        if (auto warned = context.Warn(warning.code, warning.detail); !warned) {
            return warned;
        }
    }

    auto built = BuildMaterialMask(decoded.image, mask);
    if (built) {
        return built;
    }

    if (built.Error() == ErrorCode::OutOfMemory) {
        return context.Fail(AssetDiagnosticCode::None, built.Error(), 0);
    }

    Log::Error(LogMaterialMaskImport,
               "Image {Path} cannot be a physical material mask ({Error}); use a two-dimensional "
               "image with 8 or 16 bit channels and at most {Limit} texels per side",
               source.path, ErrorCodeName(built.Error()), MaxMaterialMaskSize);
    return context.Fail(AssetDiagnosticCode::InvalidSource, built.Error(), 0);
}

// 마스크의 그림 자료만 쓴다. 사용자가 고치는 필드는 그대로다.
Result<void> WriteMask(AssetImportContext& context, ObjectHandle output, ImportedMaterialMask& mask,
                       const BulkDataRef& cells) noexcept {
    auto borrowed =
        context.Registry().ResolveForWrite<PhysicalMaterialMask>(context.Access(), output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto asset = borrowed.Value().Get();
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    PhysicalMaterialMask& written = *asset.Value();
    written.width = mask.width;
    written.height = mask.height;
    written.cells = cells;
    return Result<void>::Success();
}

} // namespace

} // namespace physical_material_mask_importer_file

namespace rocks {

using namespace physical_material_mask_importer_file;

PhysicalMaterialMaskImporter::PhysicalMaterialMaskImporter() noexcept {
    info_.id = MaskImporterId;
    info_.name = PhysicalMaterialMaskImporterName;
    info_.version = PhysicalMaterialMaskImporterVersion;
    info_.outputType = TypeIdOf<PhysicalMaterialMask>();
    info_.readableExtensions = Span<const StringView>(MaskExtensions);
    info_.fillsExistingAsset = true;
}

Result<void> PhysicalMaterialMaskImporter::Import(AssetImportContext& context) noexcept {
    if (context.Sources().Size() != 1) {
        return context.Fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
    }

    ImportedMaterialMask mask(context.Registry().ObjectAllocator());
    if (auto read = ReadMask(context, mask); !read) {
        return read;
    }

    if (mask.unknownTexels != 0) {
        if (auto warned = context.Warn(AssetDiagnosticCode::UnknownMaskColors, mask.unknownTexels);
            !warned) {
            return warned;
        }
    }

    auto output = context.Output({}, TypeIdOf<PhysicalMaterialMask>());
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    auto cells = context.AddBulk(output.Value(), Move(mask.cells));
    if (!cells) {
        return Result<void>::Failure(cells.Error());
    }

    return WriteMask(context, output.Value(), mask, cells.Value());
}

Result<void>
RegisterPhysicalMaterialMaskImporter(void* state, AssetImporterTable& table,
                                     Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto registered = table.Register(*static_cast<PhysicalMaterialMaskImporter*>(state));
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks
