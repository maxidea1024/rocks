#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../Private/Home/HomePictures.h"
#include "../Private/Projects/ProjectPicture.h"

#include <Base/InitializerList.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <RasterCodec/RasterEncode.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>

// 프로젝트 썸네일 시험이다(Docs/Design/RocksStrata 43.4.5절 7): 가운데 자르기와 크기 상한, 불투명
// 알파, 파일 고르기 순서, 깨진 파일, 타일 그림의 텍스처 수명.
namespace project_picture_tests_file {

using namespace rocks;
using asset_database_test::TempProject;
using editor::FindProjectPicture;
using editor::HasOwnProjectPicture;
using editor::HomePictures;
using editor::MakeProjectPicture;
using editor::ProjectPictureFile;
using editor::ProjectPictureSize;
using editor::ReadProjectPicture;
using editor::WriteProjectScreenshot;

raster::RasterImage MakePicture(Allocator& allocator, uint32 width, uint32 height,
                                uint8 gray) noexcept {
    raster::RasterImage image(allocator);
    image.format = raster::PixelFormat::RGBA8;
    image.width = width;
    image.height = height;
    if (image.pixels.TryResize(usize{width} * height * 4)) {
        for (usize at = 0; at < image.pixels.Size(); ++at) {
            image.pixels[at] = at % 4 == 3 ? uint8{255} : gray;
        }
    }

    return image;
}

// 임시 폴더 안의 프로젝트 하나다(기술자 파일은 만들지 않는다 — 그림 찾기는 보지 않는다).
struct PictureProject {
    explicit PictureProject(const char* tag) noexcept
        : folder(tag), files(platform::PhysicalFileSystem()) {
    }

    String PathOf(StringView relative) noexcept {
        String path(allocator);
        CHECK(path.TryAppend(folder.Root()) && path.TryAppend("/") && path.TryAppend(relative));
        return path;
    }

    bool WriteBytes(StringView name, Span<const uint8> bytes) noexcept {
        return WriteFileAtomically(files, allocator, folder.Root(), name, bytes).IsOk();
    }

    bool WritePng(StringView name, const raster::RasterImage& image) noexcept {
        Array<uint8> png(allocator);
        return raster::EncodePng(image, allocator, png).IsOk() && WriteBytes(name, png.View());
    }

    SystemAllocator allocator;
    TempProject folder;
    platform::FileSystem& files;
    String descriptor = PathOf("Game.rocksproject");
};

TEST(ProjectPicture_CropsTheCenterAndLimitsTheSize) {
    SystemAllocator allocator;
    // 왼쪽·오른쪽 끝만 밝은 넓은 그림이다. 가운데 정사각형에는 밝은 화소가 없다.
    raster::RasterImage wide = MakePicture(allocator, 800, 400, 20);
    REQUIRE(wide.pixels.Size() == usize{800} * 400 * 4);
    for (uint32 y = 0; y < 400; ++y) {
        for (uint32 x = 0; x < 800; ++x) {
            if (x < 200 || x >= 600) {
                wide.pixels[(usize{y} * 800 + x) * 4] = 250;
            }
        }
    }

    raster::RasterImage picture(allocator);
    REQUIRE(MakeProjectPicture(wide, allocator, picture));
    CHECK(picture.width == ProjectPictureSize && picture.height == ProjectPictureSize);
    bool isClean = true;
    for (usize at = 0; at < picture.pixels.Size(); at += 4) {
        isClean = isClean && picture.pixels[at] <= 21;
    }

    CHECK(isClean);

    // 작은 그림은 키우지 않는다.
    REQUIRE(MakeProjectPicture(MakePicture(allocator, 30, 50, 90), allocator, picture));
    CHECK(picture.width == 30 && picture.height == 30);
    CHECK(MakeProjectPicture(raster::RasterImage(allocator), allocator, picture).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(ProjectPicture_FindsTheOwnPictureFirst) {
    PictureProject project("project-picture-find");
    ProjectPictureFile file(project.allocator);
    REQUIRE(FindProjectPicture(project.files, project.allocator, project.descriptor.View(), file));
    CHECK(file.path.IsEmpty());

    // 끝낼 때 찍은 그림이다. viewport의 알파는 무시한다.
    raster::RasterImage view = MakePicture(project.allocator, 640, 360, 120);
    for (usize alpha = 3; alpha < view.pixels.Size(); alpha += 4) {
        view.pixels[alpha] = 0;
    }

    REQUIRE(WriteProjectScreenshot(project.files, project.allocator, project.descriptor.View(),
                                   view.pixels.View(), 640, 360));
    REQUIRE(FindProjectPicture(project.files, project.allocator, project.descriptor.View(), file));
    CHECK(file.path.View().EndsWith("AutoScreenshot.png") && file.size != 0);
    raster::RasterImage read(project.allocator);
    REQUIRE(ReadProjectPicture(project.files, project.allocator, file.path.View(), read));
    CHECK(read.width == ProjectPictureSize && read.height == ProjectPictureSize);
    CHECK(read.pixels[0] >= 119 && read.pixels[0] <= 121 && read.pixels[3] == 255);
    auto own = HasOwnProjectPicture(project.files, project.allocator, project.descriptor.View());
    CHECK(own && !own.Value());

    // 사람이 둔 그림이 먼저다.
    REQUIRE(project.WritePng("Game.png", MakePicture(project.allocator, 64, 64, 200)));
    REQUIRE(FindProjectPicture(project.files, project.allocator, project.descriptor.View(), file));
    CHECK(file.path.View().EndsWith("Game.png"));
    own = HasOwnProjectPicture(project.files, project.allocator, project.descriptor.View());
    CHECK(own && own.Value());
}

TEST(ProjectPicture_ReadsOtherFormatsAndRejectsBrokenFiles) {
    PictureProject project("project-picture-read");
    raster::RasterImage gray(project.allocator);
    gray.format = raster::PixelFormat::GA16;
    gray.width = 2;
    gray.height = 2;
    for (usize pixel = 0; pixel < 4; ++pixel) {
        // 회색 0x40.., 알파 0xFF.. (리틀엔디언)이다.
        for (const uint8 value : {uint8{0x11}, uint8{0x40}, uint8{0xFF}, uint8{0xFF}}) {
            REQUIRE(gray.pixels.TryPushBack(value));
        }
    }

    REQUIRE(project.WritePng("Gray.png", gray));
    raster::RasterImage read(project.allocator);
    REQUIRE(ReadProjectPicture(project.files, project.allocator, project.PathOf("Gray.png").View(),
                               read));
    CHECK(read.width == 2 && read.pixels[0] == 0x40 && read.pixels[1] == 0x40);
    CHECK(read.pixels[2] == 0x40 && read.pixels[3] == 0xFF);

    const uint8 broken[] = {0x89, 'P', 'N', 'G', 0, 1, 2, 3};
    REQUIRE(project.WriteBytes("Broken.png", broken));
    CHECK(!ReadProjectPicture(project.files, project.allocator, project.PathOf("Broken.png").View(),
                              read));
    CHECK(ReadProjectPicture(project.files, project.allocator, project.PathOf("Missing.png").View(),
                             read)
              .Error() == ErrorCode::NotFound);
    CHECK(WriteProjectScreenshot(project.files, project.allocator, project.descriptor.View(),
                                 broken, 640, 360)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(WriteProjectScreenshot(project.files, project.allocator, project.descriptor.View(), {}, 0,
                                 0)
              .Error() == ErrorCode::InvalidArgument);
}

// 같은 파일은 다시 올리지 않고, 바뀐 파일은 새로 올리며, 빠진 프로젝트의 텍스처는 놓는다.
TEST(HomePictures_ReloadOnlyChangedFiles) {
    PictureProject project("project-picture-home");
    ui::NullUiRenderer renderer(project.allocator);
    {
        HomePictures pictures(project.allocator, project.files, renderer);
        const String other = project.PathOf("Other.rocksproject");
        const StringView both[] = {project.descriptor.View(), other.View()};
        REQUIRE(project.WritePng("Game.png", MakePicture(project.allocator, 300, 300, 80)));
        pictures.Refresh(both);
        const ui::UiTextureId first = pictures.Find(project.descriptor.View());
        CHECK(first != ui::NoUiTexture);
        CHECK(pictures.Find(other.View()) == ui::NoUiTexture);
        CHECK(renderer.LiveTextures() == 1);
        auto desc = renderer.DescribeTexture(first);
        CHECK(desc && desc.Value().width == ProjectPictureSize);
        pictures.Refresh(both);
        CHECK(pictures.Find(project.descriptor.View()) == first);

        REQUIRE(project.WritePng("Game.png", MakePicture(project.allocator, 100, 100, 80)));
        REQUIRE(project.WritePng("Other.png", MakePicture(project.allocator, 40, 40, 10)));
        pictures.Refresh(both);
        const ui::UiTextureId second = pictures.Find(project.descriptor.View());
        CHECK(second != ui::NoUiTexture && second != first);
        CHECK(pictures.Find(other.View()) != ui::NoUiTexture);
        CHECK(renderer.LiveTextures() == 2);

        // 앞 항목이 빠져도 남은 항목은 자기 그림을 가진다.
        const ui::UiTextureId kept = pictures.Find(other.View());
        pictures.Refresh({&both[1], 1});
        CHECK(pictures.Find(project.descriptor.View()) == ui::NoUiTexture);
        CHECK(pictures.Find(other.View()) == kept);
        CHECK(renderer.LiveTextures() == 1);
    }

    CHECK(renderer.LiveTextures() == 0);
}

// 읽지 못한 그림은 없는 것으로 두고, 파일이 바뀌면 다시 읽는다.
TEST(HomePictures_BrokenFileShowsNoPicture) {
    PictureProject project("project-picture-broken");
    ui::NullUiRenderer renderer(project.allocator);
    HomePictures pictures(project.allocator, project.files, renderer);
    const StringView list[] = {project.descriptor.View()};
    const uint8 broken[] = {1, 2, 3};
    REQUIRE(project.WriteBytes("Game.png", broken));
    pictures.Refresh(list);
    pictures.Refresh(list);
    CHECK(pictures.Find(list[0]) == ui::NoUiTexture && renderer.LiveTextures() == 0);
    REQUIRE(project.WritePng("Game.png", MakePicture(project.allocator, 10, 10, 80)));
    pictures.Refresh(list);
    CHECK(pictures.Find(list[0]) != ui::NoUiTexture);
}

} // namespace project_picture_tests_file
