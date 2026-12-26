#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/RenderTargetSaveDialog.h"
#include "../Private/RenderTargetStaticTexture.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <Object/NativeClass.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 정적 텍스처 만들기와 파일 쓰기의 시험이다(Docs/Design/RenderTargetTexture.ko.md 8.1·8.2절).
namespace render_target_static_texture_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::editor_session_test;
using editor::RenderTargetImages;
using graphics::PixelFormat;

// 모든 byte가 value인 이미지다.
RenderTargetRead MakeRead(Allocator& allocator, PixelFormat format, uint32 width, uint32 height,
                          uint32 texelBytes, uint8 value) noexcept {
    RenderTargetRead read;
    read.width = width;
    read.height = height;
    read.format = format;
    read.rowBytes = width * texelBytes;
    auto pixels = render::RenderBlob::TryAllocate(allocator, usize{read.rowBytes} * height);
    CHECK(pixels);
    if (pixels) {
        read.pixels = Move(pixels.Value());
        platform::MemorySet(read.pixels.MutableView().Data(), value, read.pixels.Size());
    }

    return read;
}

// 이미지마다 byte가 1, 2, 3…인 render target이다.
void FillImages(Allocator& allocator, TextureDimension dimension, PixelFormat format,
                uint32 texelBytes, uint32 count, RenderTargetImages& out) noexcept {
    out.dimension = dimension;
    out.width = 4;
    out.height = 4;
    out.format = format;
    for (uint32 index = 0; index < count; ++index) {
        CHECK(out.images.TryPushBack(
            MakeRead(allocator, format, 4, 4, texelBytes, static_cast<uint8>(index + 1))));
    }
}

// 만든 에셋을 열어 fn(텍스처)을 부르고 닫는다.
template <class Fn>
bool WithTexture(EditorPackageSet& set, const AssetId& id, Fn&& fn) noexcept {
    auto package = set.Open(id);
    if (!package) {
        return false;
    }

    ObjectRegistry& registry = set.Registry();
    auto object = registry.FindChild(registry.OwnerAccess(), package.Value(), StringView());
    const bool seen = object && WithBorrow<Texture>(registry, object.Value(), fn);
    return set.Close(id) && seen;
}

TEST(RenderTargetStaticTexture_CreatesEachDimension) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterTextureTypes(env.modules));
    SessionScene scene(env, "render-target-static", "render-target-static-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    EditorAssetSession& session = scene.session;
    struct Row {
        TextureDimension dimension;
        uint32 count;
        TypeId type;
        StringView path;
    };

    const Row rows[] = {
        {TextureDimension::Texture2D, 1, ObjectTypeIdOf<Texture2D>(), "/Game/RT_Flat_Tex"},
        {TextureDimension::Texture2DArray, 3, ObjectTypeIdOf<Texture2DArray>(),
         "/Game/RT_Array_Tex"},
        {TextureDimension::TextureCube, 6, ObjectTypeIdOf<TextureCube>(), "/Game/RT_Cube_Tex"},
        {TextureDimension::Volume, 5, ObjectTypeIdOf<VolumeTexture>(), "/Game/RT_Volume_Tex"},
    };
    for (const Row& row : rows) {
        RenderTargetImages images(env.allocator);
        FillImages(env.allocator, row.dimension, PixelFormat::RGBA16Float, 8, row.count, images);
        auto made =
            editor::CreateRenderTargetStaticTexture(env.allocator, session, row.path, images);
        REQUIRE(made);
        const AssetIndexEntry* entry = scene.Entry(row.path);
        REQUIRE(entry != nullptr);
        CHECK(entry->id == made.Value());

        // 원본은 이미지를 차례로 이은 것이다.
        Array<uint8> expected(env.allocator);
        for (const RenderTargetRead& image : images.images) {
            REQUIRE(expected.TryAppend(image.pixels.View()));
        }

        CHECK(WithTexture(session.Packages(), made.Value(), [&](Texture& texture) noexcept {
            CHECK(texture.source.format == TextureSourceFormat::RGBA16F);
            CHECK(texture.source.sizeX == 4 && texture.source.sizeY == 4);
            CHECK(texture.source.numSlices == row.count && texture.source.numMips == 1);
            CHECK(texture.source.bulk.rawBytes == expected.Size());
            CHECK(texture.source.bulk.hash == ContentHasher::Hash(expected.View()));
            CHECK(texture.compressionSettings == TextureCompressionSettings::HDR);
            CHECK(texture.srgb == 0 && texture.lodGroup == TextureGroup::World);
            CHECK(texture.mipGenSettings == TextureMipGenSettings::NoMipmaps);
            return true;
        }));
    }

    CHECK(editor::RenderTargetStaticTextureType(TextureDimension::TextureCubeArray) == TypeId{});
}

// 이름이 차 있으면 다음 이름이고, 되돌리기 한 번에 하나가 없어진다. sRGB 형식은 sRGB 텍스처다.
TEST(RenderTargetStaticTexture_KeepsTakenNames) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterTextureTypes(env.modules));
    SessionScene scene(env, "render-target-names", "render-target-names-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    EditorAssetSession& session = scene.session;
    RenderTargetImages images(env.allocator);
    FillImages(env.allocator, TextureDimension::Texture2D, PixelFormat::RGBA8UnormSrgb, 4, 1,
               images);
    auto first =
        editor::CreateRenderTargetStaticTexture(env.allocator, session, "/Game/RT_Tex", images);
    auto second =
        editor::CreateRenderTargetStaticTexture(env.allocator, session, "/Game/RT_Tex", images);
    REQUIRE(first && second);
    CHECK(first.Value() != second.Value());
    CHECK(scene.Entry("/Game/RT_Tex") != nullptr && scene.Entry("/Game/RT_Tex1") != nullptr);
    CHECK(WithTexture(session.Packages(), first.Value(), [](Texture& texture) noexcept {
        return texture.srgb == 1 &&
               texture.compressionSettings == TextureCompressionSettings::Default;
    }));

    editor::AssetOperationReport report(env.allocator);
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/RT_Tex") != nullptr && scene.Entry("/Game/RT_Tex1") == nullptr);
    REQUIRE(session.Undo(report));
    CHECK(scene.Entry("/Game/RT_Tex") == nullptr);
}

// 정수 형식과 맞지 않는 이미지는 아무것도 만들지 않는다.
TEST(RenderTargetStaticTexture_RejectsWithoutAsset) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterTextureTypes(env.modules));
    SessionScene scene(env, "render-target-reject", "render-target-reject-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    RenderTargetImages images(env.allocator);
    FillImages(env.allocator, TextureDimension::Texture2D, PixelFormat::R32Uint, 4, 1, images);
    CHECK(editor::CreateRenderTargetStaticTexture(env.allocator, scene.session, "/Game/RT_Tex",
                                                  images)
              .Error() == ErrorCode::Unsupported);

    RenderTargetImages odd(env.allocator);
    FillImages(env.allocator, TextureDimension::Texture2DArray, PixelFormat::R8Unorm, 1, 2, odd);
    odd.images[1] = MakeRead(env.allocator, PixelFormat::R8Unorm, 2, 4, 1, 1);
    CHECK(editor::CreateRenderTargetStaticTexture(env.allocator, scene.session, "/Game/RT_Tex", odd)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Entry("/Game/RT_Tex") == nullptr);
}

// 고른 경로에 쓴다. 쓰지 못하면 오류를 알린다.
TEST(RenderTargetSaveDialog_WritesFile) {
    SystemAllocator allocator;
    TempProject folder("render-target-export");
    REQUIRE(folder.made);
    auto made = SharedPtr<editor::RenderTargetSaveDialog>::TryMake(allocator, allocator);
    REQUIRE(made);
    editor::RenderTargetSaveDialog& dialog = *made.Value();
    uint32 calls = 0;
    ErrorCode last = ErrorCode::None;
    const auto done = [&]() noexcept {
        return editor::RenderTargetSaveDialog::Done::CreateLambda(
            [&calls, &last](StringView, ErrorCode error) noexcept {
                ++calls;
                last = error;
            });
    };
    String path(allocator);
    REQUIRE(path.TryAssign(folder.Root()) && path.TryAppend("/RT_Map.png"));
    dialog.Hold(MakeRead(allocator, PixelFormat::RGBA8Unorm, 2, 2, 4, 9), done());
    dialog.SaveTo(path.View());
    CHECK(calls == 1 && last == ErrorCode::None && FileExists(path.View()));

    String refused(allocator);
    REQUIRE(refused.TryAssign(folder.Root()) && refused.TryAppend("/RT_Integer.png"));
    dialog.Hold(MakeRead(allocator, PixelFormat::R32Uint, 2, 2, 4, 9), done());
    dialog.SaveTo(refused.View());
    CHECK(calls == 2 && last == ErrorCode::Unsupported && !FileExists(refused.View()));
}

} // namespace render_target_static_texture_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
