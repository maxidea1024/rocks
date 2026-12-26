#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RenderTargetStaticTexture.h"

#include "EditorTextureLog.h"
#include "RenderTargetPixels.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// Docs/Design/RenderTargetTexture.ko.md 8.1절.
namespace rocks::editor {

namespace {

// 만들기의 init이 쓸 값이다.
struct StaticTextureContent {
    explicit StaticTextureContent(Allocator& allocator) noexcept : texels(allocator) {
    }

    RenderTargetSourceFormat format;
    TextureSource source;
    Array<uint8> texels;
};

Result<void> BuildContent(const RenderTargetImages& images, StaticTextureContent& out) noexcept {
    auto format = RenderTargetSourceFormatOf(images.format);
    if (!format) {
        return Result<void>::Failure(format.Error());
    }

    out.format = format.Value();
    out.source.format = out.format.source;
    out.source.sizeX = images.width;
    out.source.sizeY = images.height;
    out.source.numSlices = static_cast<uint32>(images.images.Size());
    const uint64 bytes =
        TextureSourceBytes(out.source.format, images.width, images.height, out.source.numSlices, 1,
                           images.dimension == TextureDimension::Volume);
    if (auto reserved = out.texels.TryReserve(static_cast<usize>(bytes)); !reserved) {
        return reserved;
    }

    for (const RenderTargetRead& image : images.images) {
        if (image.width != images.width || image.height != images.height ||
            image.format != images.format) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = AppendRenderTargetTexels(image, out.texels); !added) {
            return added;
        }
    }

    return bytes != 0 && out.texels.Size() == bytes
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> FillTexture(const AssetCreateInitArgs& args, StaticTextureContent& content) noexcept {
    auto bulk = args.packages.StageBulk(args.asset, Move(content.texels));
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    auto borrowed =
        args.packages.Registry().ResolveForWrite<Texture>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    Texture& texture = *value.Value();
    content.source.bulk = bulk.Value();
    texture.source = content.source;
    texture.compressionSettings = content.format.compression;
    texture.srgb = content.format.isSrgb ? 1 : 0;
    texture.mipGenSettings = TextureMipGenSettings::NoMipmaps;
    return Result<void>::Success();
}

} // namespace

TypeId RenderTargetStaticTextureType(TextureDimension dimension) noexcept {
    switch (dimension) {
    case TextureDimension::Texture2D:
        return ObjectTypeIdOf<Texture2D>();
    case TextureDimension::Texture2DArray:
        return ObjectTypeIdOf<Texture2DArray>();
    case TextureDimension::TextureCube:
        return ObjectTypeIdOf<TextureCube>();
    case TextureDimension::Volume:
        return ObjectTypeIdOf<VolumeTexture>();
    case TextureDimension::TextureCubeArray:
        break;
    }

    return TypeId{};
}

Result<AssetId> CreateRenderTargetStaticTexture(Allocator& allocator, EditorAssetSession& session,
                                                StringView path,
                                                const RenderTargetImages& images) noexcept {
    StaticTextureContent content(allocator);
    if (auto built = BuildContent(images, content); !built) {
        return Result<AssetId>::Failure(built.Error());
    }

    const auto init =
        AssetCreateInitializer::CreateLambda([&content](const AssetCreateInitArgs& args) noexcept {
            auto filled = FillTexture(args, content);
            if (!filled && args.failure != nullptr) {
                *args.failure = AssetDiagnostic{};
                args.failure->error = filled.Error();
                args.failure->asset = args.asset;
            }

            return filled;
        });
    AssetOperationReport report(allocator);
    if (auto created = session.CreateAsset(path, RenderTargetStaticTextureType(images.dimension),
                                           init, report);
        !created) {
        Log::Error(LogEditorTexture,
                   "The static texture '{Path}' could not be created ({Error}, {Diagnostic})", path,
                   ErrorCodeName(created.Error()), AssetDiagnosticName(report.diagnostic.code));
        return Result<AssetId>::Failure(created.Error());
    }

    return Result<AssetId>::Success(report.id);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
